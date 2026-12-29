// engines.cpp — motores (components): listar, remover, quarentena, restaurar.
#include "strata.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <mutex>
#include <set>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace strata {

namespace {

const std::string QUARANTINE = ".strataui-removed";
double ENGINES_TTL = 5.0;

struct EnginesCache {
    std::mutex mutex;
    double at = 0.0;
    bool has = false;
    Json data;
};
EnginesCache g_engines_cache;

double now_seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void invalidate_engines_cache() {
    std::lock_guard<std::mutex> lock(g_engines_cache.mutex);
    g_engines_cache.at = 0.0;
    g_engines_cache.has = false;
    g_engines_cache.data = Json::null();
}

std::string quarantine_label(const std::string& family) {
    if (family == "qwen") return "qwen";
    size_t colon = family.find(':');
    return "shape-" + (colon == std::string::npos ? std::string() : family.substr(colon + 1));
}

std::string quarantine_family(const std::string& label) {
    if (label == "qwen") return "qwen";
    if (label.rfind("shape-", 0) == 0) return "shape:" + label.substr(6);
    return label;
}

std::string original_slot(const std::string& root, const std::string& family,
                          const std::string& folder) {
    if (family == "qwen") return root + "/engine/" + folder;
    size_t colon = family.find(':');
    return root + "/shapes/" + family.substr(colon + 1) + "/engine/" + folder;
}

// O state.json do proprio Strata que aponta o motor em uso (um por familia).
std::string engine_state_file(const std::string& root, const std::string& family) {
    if (family == "qwen") return root + "/.updates/state.json";
    if (family.rfind("shape:", 0) == 0) {
        std::string shape = family.substr(6);
        if (!shape.empty() && shape.size() <= 40) {
            bool ok = true;
            for (char c : shape)
                if (!(isalnum((unsigned char)c) || c == '_')) { ok = false; break; }
            if (ok) return root + "/shapes/" + shape + "/.updates/state.json";
        }
    }
    return "";
}

// Tira do estado do Strata as marcas que ficariam apontando para um motor ja apagado.
std::string forget_engine(const std::string& root, const std::string& family,
                          const std::string& folder, const std::string& version) {
    std::string path = engine_state_file(root, family);
    if (path.empty() || !is_file(path)) return "";
    Json data = read_json(path);
    if (!data.is_object()) return "";
    const Json* engine = data.find("engine");
    if (!engine || !engine->is_object()) return "";
    Json section = *engine;
    bool changed = false;
    for (const char* key : {"active", "previous", "pinned"}) {
        const Json* v = section.find(key);
        if (v && v->is_string() && v->as_string() == folder) {
            section.remove(key);
            changed = true;
        }
    }
    const Json* failed = section.find("failed");
    if (failed && failed->is_object()) {
        Json failed_copy = *failed;
        for (const auto& kv : failed_copy.o) {
            if (kv.first == version) {
                failed_copy.o.erase(std::remove_if(failed_copy.o.begin(), failed_copy.o.end(),
                    [&](const auto& pair) { return pair.first == version; }),
                    failed_copy.o.end());
                changed = true;
                break;
            }
        }
        if (failed_copy.o.empty()) section.remove("failed");
        else section.set("failed", std::move(failed_copy));
    }
    if (!changed) return "";
    // re-grava o estado inteiro (a secao "engine" no lugar antigo)
    Json out = data;
    out.set("engine", std::move(section));
    std::string saved = backup(path);
    write_json(path, out);
    return saved;
}

// Plano B (sem o CLI): as pastas de motor que existem.
std::pair<std::vector<Json>, long long> engines_on_disk(const std::string& root) {
    std::vector<Json> rows;
    long long total = 0;
    struct Spot { std::string family; std::string title; std::string folder_root; };
    std::vector<Spot> spots;
    spots.push_back({"qwen", "Qwen e outros modelos", root + "/engine"});
    std::vector<std::string> shapes;
    for (const auto& name : list_dir_sorted(root + "/shapes")) {
        if (name[0] == '.') continue;
        if (is_dir(root + "/shapes/" + name + "/engine"))
            shapes.push_back(name);
    }
    for (const auto& shape : shapes)
        spots.push_back({"shape:" + shape, shape, root + "/shapes/" + shape + "/engine"});
    for (const auto& spot : spots) {
        std::vector<std::string> folders;
        for (const auto& name : list_dir_sorted(spot.folder_root)) {
            if (name[0] == '.') continue;
            if (is_dir(spot.folder_root + "/" + name)) folders.push_back(name);
        }
        std::sort(folders.begin(), folders.end(), std::greater<std::string>());
        for (const auto& name : folders) {
            std::string folder = spot.folder_root + "/" + name;
            long long size = walk_bytes(folder);
            total += size;
            std::vector<std::string> parts;
            size_t start = 0;
            while (true) {
                size_t dash = name.find('-', start);
                if (dash == std::string::npos) { parts.push_back(name.substr(start)); break; }
                parts.push_back(name.substr(start, dash - start));
                start = dash + 1;
            }
            Json row = Json::object();
            row.set("family", Json::string(spot.family));
            row.set("family_title", Json::string(spot.title));
            row.set("folder", Json::string(name));
            row.set("version", Json::string(parts.empty() || parts[0].empty() ? name : parts[0]));
            row.set("backend", Json::string(parts.size() > 2 ? parts[2] : ""));
            row.set("platform", Json::string(parts.size() > 1 ? parts[1] : ""));
            row.set("bytes", Json::integer(size));
            row.set("active", Json::null());
            row.set("running", Json::boolean(false));
            row.set("newest", Json::boolean(false));
            row.set("local", Json::boolean(false));
            row.set("signed", Json::boolean(false));
            row.set("can_delete", Json::boolean(true));
            row.set("blocked", Json::string(""));
            row.set("blocked_code", Json::string(""));
            row.set("path", Json::string(folder));
            rows.push_back(std::move(row));
        }
    }
    return {rows, total};
}

}  // namespace

std::vector<Json> list_removed_engines(const std::string& root) {
    std::vector<Json> rows;
    std::string base = root + "/" + QUARANTINE;
    std::vector<std::string> labels;
    for (const auto& name : list_dir_sorted(base)) {
        if (name[0] == '.') continue;
        if (is_dir(base + "/" + name)) labels.push_back(name);
    }
    for (const auto& label : labels) {
        std::string family = quarantine_family(label);
        std::vector<std::string> folders;
        for (const auto& name : list_dir_sorted(base + "/" + label)) {
            if (name[0] == '.') continue;
            if (is_dir(base + "/" + label + "/" + name)) folders.push_back(name);
        }
        std::sort(folders.begin(), folders.end(), std::greater<std::string>());
        for (const auto& name : folders) {
            std::string folder = base + "/" + label + "/" + name;
            std::vector<std::string> parts;
            size_t start = 0;
            while (true) {
                size_t dash = name.find('-', start);
                if (dash == std::string::npos) { parts.push_back(name.substr(start)); break; }
                parts.push_back(name.substr(start, dash - start));
                start = dash + 1;
            }
            Json row = Json::object();
            row.set("family", Json::string(family));
            row.set("folder", Json::string(name));
            row.set("version", Json::string(parts.empty() || parts[0].empty() ? name : parts[0]));
            row.set("backend", Json::string(parts.size() > 2 ? parts[2] : ""));
            row.set("bytes", Json::integer(walk_bytes(folder)));
            row.set("saved_at", Json::real(file_mtime(folder)));
            row.set("path", Json::string(folder));
            row.set("original", Json::string(original_slot(root, family, name)));
            rows.push_back(std::move(row));
        }
    }
    return rows;
}

Json list_engines(bool force) {
    {
        std::lock_guard<std::mutex> lock(g_engines_cache.mutex);
        if (g_engines_cache.has && !force && now_seconds() - g_engines_cache.at < ENGINES_TTL)
            return g_engines_cache.data;
    }
    Json data;
    std::string exe = strata_exe();
    CmdResult res;
    if (!exe.empty()) res = run_cmd({exe, "components", "engines", "--output", "json"}, 90);
    else { res.ok = false; res.has_json = false; }

    const Json* payload = (res.has_json && res.json.is_object()) ? &res.json : nullptr;
    bool cli = payload && payload->find("families") && payload->find("families")->is_array();
    std::vector<Json> rows;
    long long total = 0;
    bool serving = false;
    std::string where = components_dir();
    std::string note;
    if (cli) {
        const Json* cd = payload->find("components_dir");
        if (cd && cd->is_string() && !cd->as_string().empty()) where = cd->as_string();
        const Json* sv = payload->find("serving");
        serving = sv && sv->is_bool() && sv->as_bool();
        const Json* tb = payload->find("total_bytes");
        if (tb && tb->is_number()) total = tb->as_int();
        for (const auto& fam : payload->find("families")->a) {
            std::string family = "qwen";
            const Json* fam_family = fam.find("family");
            if (fam_family && fam_family->is_string() && !fam_family->as_string().empty())
                family = fam_family->as_string();
            std::string title = family;
            const Json* fam_title = fam.find("title");
            if (fam_title && fam_title->is_string() && !fam_title->as_string().empty())
                title = fam_title->as_string();
            else {
                size_t colon = title.find("shape:");
                if (colon != std::string::npos) title = title.substr(colon + 6);
            }
            const Json* engines = fam.find("engines");
            if (!engines || !engines->is_array()) continue;
            for (const auto& entry : engines->a) {
                auto str_field = [&](const char* key) {
                    const Json* v = entry.find(key);
                    return (v && v->is_string()) ? v->as_string() : std::string();
                };
                auto bool_field = [&](const char* key) {
                    const Json* v = entry.find(key);
                    return v && v->is_bool() && v->as_bool();
                };
                auto int_field = [&](const char* key) {
                    const Json* v = entry.find(key);
                    return (v && v->is_number()) ? v->as_int() : 0LL;
                };
                Json row = Json::object();
                row.set("family", Json::string(family));
                row.set("family_title", Json::string(title));
                row.set("folder", Json::string(str_field("folder")));
                row.set("version", Json::string(str_field("version")));
                row.set("backend", Json::string(str_field("backend")));
                row.set("platform", Json::string(str_field("platform")));
                row.set("bytes", Json::integer(int_field("bytes")));
                row.set("active", Json::boolean(bool_field("active")));
                row.set("running", Json::boolean(bool_field("running")));
                row.set("newest", Json::boolean(bool_field("newest")));
                row.set("local", Json::boolean(bool_field("local")));
                row.set("signed", Json::boolean(bool_field("signed")));
                row.set("can_delete", Json::boolean(bool_field("can_delete")));
                row.set("blocked", Json::string(str_field("delete_blocked")));
                row.set("blocked_code", Json::string(str_field("blocked_code")));
                row.set("path", Json::string(str_field("path")));
                rows.push_back(std::move(row));
            }
        }
    } else {
        auto [disk_rows, disk_total] = engines_on_disk(where);
        rows = std::move(disk_rows);
        total = disk_total;
        note = "o comando strata nao respondeu agora: a lista veio so das pastas, entao nao da para "
               "saber por aqui qual motor esta em uso";
    }
    data = Json::object();
    data.set("ok", Json::boolean(true));
    Json rows_json = Json::array();
    for (auto& r : rows) rows_json.a.push_back(std::move(r));
    data.set("engines", std::move(rows_json));
    data.set("total_bytes", Json::integer(total));
    data.set("serving", Json::boolean(serving));
    data.set("dir", Json::string(where));
    data.set("cli", Json::boolean(cli));
    data.set("note", Json::string(note));
    Json removed = Json::array();
    for (const auto& r : list_removed_engines(where)) removed.a.push_back(r);
    data.set("removed", std::move(removed));
    {
        std::lock_guard<std::mutex> lock(g_engines_cache.mutex);
        g_engines_cache.at = now_seconds();
        g_engines_cache.has = true;
        g_engines_cache.data = data;
    }
    return data;
}

// Apaga a pasta do motor como o CLI faria (renomeia antes, para nao deixar meia pasta).
static Json remove_engine_direct(const Json& row, const std::string& where) {
    Json out = Json::object();
    std::string root = resolve_path(where);
    std::string target = resolve_path(row["path"].to_display());
    if (target != root && !(root.size() < target.size() && target.compare(0, root.size(), root) == 0
                             && target[root.size()] == '/')) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(403));
        out.set("error", Json::string("a pasta do motor esta fora da pasta de componentes"));
        return out;
    }
    if (file_name(target) != row["folder"].to_display() || !is_dir(target)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string(
            "a pasta desse motor nao existe mais (talvez ja tenha sido removida): nada foi feito"));
        return out;
    }
    if (!is_file(target + "/engine-component.json") && !is_file(target + "/BUILD.json")) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string(
            "essa pasta nao parece um motor do Strata (falta engine-component.json): nada foi apagado"));
        return out;
    }
    std::string aside = parent_dir(target) + "/.deleting-" + random_hex4();
    if (::rename(target.c_str(), aside.c_str()) != 0) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(500));
        out.set("error", Json::string(std::string("nada foi apagado: ") + std::strerror(errno)));
        return out;
    }
    remove_tree(aside);
    std::string kept = forget_engine(root, row["family"].to_display(), row["folder"].to_display(),
                                     row["version"].to_display());
    invalidate_engines_cache();
    out.set("ok", Json::boolean(true));
    out.set("removed", Json::string(row["folder"].to_display()));
    out.set("version", row["version"]);
    out.set("family", row["family"]);
    out.set("freed_bytes", Json::integer(row["bytes"].is_number() ? row["bytes"].as_int() : 0));
    out.set("state_backup", kept.empty() ? Json::null() : Json::string(kept));
    out.set("note", Json::string(
        "motor removido. Fora a pasta do motor, nada mudou: modelos, pesos e ajustes continuam "
        "iguais - mas o Strata nao inicia modelo nenhum ate ter um motor de novo. Use \"Atualizar / "
        "reinstalar motor\" (strata update) para baixar outro."));
    return out;
}

static Json unlist_engine(const Json& row, const std::string& where) {
    Json out = Json::object();
    std::string root = resolve_path(where);
    std::string target = resolve_path(row["path"].to_display());
    if (target != root && !(root.size() < target.size() && target.compare(0, root.size(), root) == 0
                             && target[root.size()] == '/')) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(403));
        out.set("error", Json::string("a pasta do motor esta fora da pasta de componentes"));
        return out;
    }
    if (file_name(target) != row["folder"].to_display() || !is_dir(target)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string("a pasta desse motor nao existe mais: nada foi feito"));
        return out;
    }
    std::string family = row["family"].is_string() && !row["family"].as_string().empty()
                           ? row["family"].as_string() : "qwen";
    std::string spot = root + "/" + QUARANTINE + "/" + quarantine_label(family) + "/"
                     + row["folder"].to_display();
    if (is_dir(spot) || is_file(spot)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string("ja existe um motor removido com a pasta '"
            + row["folder"].to_display() + "' em " + QUARANTINE
            + ". Restaure ou apague esse antes: nada foi feito"));
        return out;
    }
    mkdir_parents(parent_dir(spot));
    if (::rename(target.c_str(), spot.c_str()) != 0) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(500));
        out.set("error", Json::string(std::string("nada foi movido: ") + std::strerror(errno)));
        return out;
    }
    std::string kept = forget_engine(root, family, row["folder"].to_display(),
                                     row["version"].to_display());
    invalidate_engines_cache();
    out.set("ok", Json::boolean(true));
    out.set("unlisted", Json::boolean(true));
    out.set("removed", Json::string(row["folder"].to_display()));
    out.set("version", row["version"]);
    out.set("family", Json::string(family));
    out.set("kept_bytes", Json::integer(row["bytes"].is_number() ? row["bytes"].as_int() : 0));
    out.set("state_backup", kept.empty() ? Json::null() : Json::string(kept));
    out.set("quarantine", Json::string(spot));
    out.set("note", Json::string("motor " + row["version"].to_display() + " saiu da lista ("
        + size_text(row["bytes"].is_number() ? (double)row["bytes"].as_int() : 0)
        + " continuam no disco) e volta com \"Restaurar\". Modelos, pesos e ajustes nao foram "
          "tocados; ate restaurar, o Strata nao inicia modelo nenhum."));
    return out;
}

static void sweep_quarantine(const std::string& label_dir) {
    if (!is_dir(label_dir)) return;
    bool has_dir = false;
    for (const auto& name : list_dir_sorted(label_dir)) {
        if (name[0] == '.') continue;
        if (is_dir(label_dir + "/" + name)) { has_dir = true; break; }
    }
    if (!has_dir) rmdir(label_dir.c_str());
}

Json restore_engine(const std::string& family_in, const std::string& folder_in) {
    Json out = Json::object();
    std::string folder = folder_in;
    size_t b = folder.find_first_not_of(" \t\r\n");
    size_t e = folder.find_last_not_of(" \t\r\n");
    folder = (b == std::string::npos) ? "" : folder.substr(b, e - b + 1);
    if (!engine_folder_ok(folder)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(400));
        out.set("error", Json::string(
            "nome de pasta de motor invalido (esperado algo como 0.1.73-linux-x86_64-hip-rx6000)"));
        return out;
    }
    std::string family = family_in;
    b = family.find_first_not_of(" \t\r\n");
    e = family.find_last_not_of(" \t\r\n");
    family = (b == std::string::npos) ? "" : family.substr(b, e - b + 1);
    if (family.empty()) family = "qwen";
    if (!engine_family_ok(family)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(400));
        out.set("error", Json::string("familia de motor invalida"));
        return out;
    }
    Json listing = list_engines(true);
    std::string root = resolve_path(listing["dir"].is_string() && !listing["dir"].as_string().empty()
                                        ? listing["dir"].as_string() : components_dir());
    std::string spot = root + "/" + QUARANTINE + "/" + quarantine_label(family) + "/" + folder;
    std::string dest = original_slot(root, family, folder);
    if (!is_dir(spot)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string("'" + folder
            + "' nao esta entre os motores removidos da lista (talvez ja tenha sido restaurado ou "
              "apagado): nada foi movido"));
        return out;
    }
    if (is_dir(dest)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string("ja existe um motor na pasta original (" + dest
            + "). Apague ou tire da lista esse antes de restaurar: nada foi movido"));
        return out;
    }
    mkdir_parents(parent_dir(dest));
    if (::rename(spot.c_str(), dest.c_str()) != 0) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(500));
        out.set("error", Json::string(std::string("nada foi movido: ") + std::strerror(errno)));
        return out;
    }
    sweep_quarantine(parent_dir(spot));
    invalidate_engines_cache();
    out.set("ok", Json::boolean(true));
    out.set("restored", Json::string(folder));
    out.set("family", Json::string(family));
    out.set("path", Json::string(dest));
    out.set("note", Json::string(
        "motor de volta a lista. O Strata volta a considera-lo no proximo start (se houver mais de "
        "um, `strata components use newest` fixa o mais novo)."));
    return out;
}

Json remove_engine(const std::string& folder_in, const std::string& family_in, bool force,
                   const std::string& typed, const std::string& mode_in) {
    Json out = Json::object();
    std::string folder = folder_in;
    size_t b = folder.find_first_not_of(" \t\r\n");
    size_t e = folder.find_last_not_of(" \t\r\n");
    folder = (b == std::string::npos) ? "" : folder.substr(b, e - b + 1);
    if (!engine_folder_ok(folder)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(400));
        out.set("error", Json::string(
            "nome de pasta de motor invalido (esperado algo como 0.1.73-linux-x86_64-hip-rx6000)"));
        return out;
    }
    std::string family = family_in;
    b = family.find_first_not_of(" \t\r\n");
    e = family.find_last_not_of(" \t\r\n");
    family = (b == std::string::npos) ? "" : family.substr(b, e - b + 1);
    if (!family.empty() && !engine_family_ok(family)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(400));
        out.set("error", Json::string("familia de motor invalida"));
        return out;
    }
    std::string mode = mode_in;
    b = mode.find_first_not_of(" \t\r\n");
    e = mode.find_last_not_of(" \t\r\n");
    mode = (b == std::string::npos) ? "" : mode.substr(b, e - b + 1);
    for (auto& c : mode) c = (char)tolower((unsigned char)c);
    if (mode.empty()) mode = "unlist";
    if (mode != "unlist" && mode != "delete") {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(400));
        out.set("error", Json::string("modo invalido (use 'unlist' ou 'delete')"));
        return out;
    }
    Json listing = list_engines(true);
    Json row;
    if (listing["engines"].is_array()) {
        for (const auto& entry : listing["engines"].a) {
            if (entry["folder"].to_display() != folder) continue;
            if (!family.empty() && entry["family"].to_display() != family) continue;
            row = entry;
            break;
        }
    }
    if (row.is_null()) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string("o motor '" + folder
            + "' nao esta instalado agora, entao nao ha o que remover. Recarregue a lista de "
              "motores."));
        return out;
    }
    bool running = row["running"].is_bool() && row["running"].as_bool();
    if (running) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string(
            "um programa esta usando este motor agora (o modelo esta rodando). Pare o modelo e "
            "tente de novo: nada foi apagado."));
        return out;
    }
    bool serving = listing["serving"].is_bool() && listing["serving"].as_bool();
    if (serving) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("blocked_code", Json::string("serving"));
        out.set("error", Json::string(
            "o Strata esta servindo um modelo agora, entao mexer no motor esta bloqueado. Pare o "
            "modelo no cartao 'Carregar o modelo' (botao Parar motor) ou com Ctrl+C no terminal "
            "onde ele roda, e repita: nada foi movido."));
        return out;
    }
    std::string where = listing["dir"].is_string() && !listing["dir"].as_string().empty()
                          ? listing["dir"].as_string() : components_dir();
    if (mode == "unlist") return unlist_engine(row, where);

    bool in_use = row["active"].is_bool() && row["active"].as_bool();
    bool unknown = row["active"].is_null();
    if ((in_use || unknown) && !force) {
        std::string reason = in_use
            ? "este e o motor EM USO - o padrao do aplicativo"
            : "nao foi possivel confirmar qual motor esta em uso";
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("blocked_code", Json::string("active"));
        out.set("error", Json::string(reason
            + ", e o Strata por si so recusa remove-lo. Sem motor, nenhum modelo inicia ate "
              "reinstalar (strata update). Se for mesmo isso que voce quer, repita confirmando a "
              "versao digitada a mao: nada foi apagado."));
        return out;
    }
    if (force && !typed_ok(typed, {row["version"].to_display(), folder})) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(400));
        out.set("error", Json::string("a confirmacao nao confere: para remover o motor em uso, digite "
            "a versao dele (" + row["version"].to_display() + "). Nada foi apagado."));
        return out;
    }
    bool cli = listing["cli"].is_bool() && listing["cli"].as_bool();
    if (in_use || unknown || !cli) return remove_engine_direct(row, where);
    std::string exe = strata_exe();
    if (exe.empty()) {
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string("comando strata nao encontrado"));
        return out;
    }
    std::vector<std::string> argv = {exe, "components", "remove", folder, "--force", "--output", "json"};
    if (row["family"].is_string() && !row["family"].as_string().empty()) {
        argv.push_back("--family");
        argv.push_back(row["family"].as_string());
    }
    CmdResult res = humanize(run_cmd(argv, 300));
    invalidate_engines_cache();
    Json result = cmd_to_json(res);
    if (res.ok) {
        long long freed = row["bytes"].is_number() ? row["bytes"].as_int() : 0;
        if (res.has_json && res.json.is_object()) {
            const Json* fb = res.json.find("freed_bytes");
            if (fb && fb->is_number() && fb->as_int() != 0) freed = fb->as_int();
        }
        result.set("removed", Json::string(folder));
        result.set("freed_bytes", Json::integer(freed));
        result.set("note", Json::string("motor " + row["version"].to_display()
            + " removido pelo proprio Strata (" + size_text((double)freed)
            + " liberados); modelos e ajustes nao foram tocados"));
    }
    return result;
}

}  // namespace strata