// models.cpp — modelos: listar, descrever, quarentena, remover (porta de server.py).
#include "strata.hpp"
#include "catalog.hpp"

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits.h>
#include <set>
#include <sstream>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace strata {

// --- helpers de args (mesma semantica dos de server.py) ---------------------
static const std::vector<std::string> CONTEXT_FLAGS = {"--max-context", "--ctx", "--context"};
static const std::vector<std::string> WEIGHT_FLAGS = {"--native", "--native-dense-gguf",
                                                      "--ple-gguf", "--expert-profile", "--mmproj"};
static const std::vector<std::string> MTP_MODE_WORDS = {"on", "off", "auto"};

static std::string arg_value(const std::vector<std::string>& args,
                             const std::vector<std::string>& flags) {
    for (const auto& flag : flags) {
        for (size_t i = 0; i + 1 < args.size(); ++i)
            if (args[i] == flag) return args[i + 1];
    }
    return "";   // "" = ausente (None no Python)
}

static bool has_arg(const std::vector<std::string>& args, const std::string& flag) {
    for (const auto& a : args) if (a == flag) return true;
    return false;
}

static std::string lower_strip(const std::string& s) {
    std::string out = s;
    for (auto& c : out) c = (char)tolower((unsigned char)c);
    size_t b = out.find_first_not_of(" \t\r\n");
    size_t e = out.find_last_not_of(" \t\r\n");
    return (b == std::string::npos) ? "" : out.substr(b, e - b + 1);
}

// --- instalacoes -------------------------------------------------------------
std::vector<std::string> install_dirs() {
    std::vector<std::string> dirs;
    const char* override = getenv("STRATA_INSTALL_DIR");
    if (override && *override) {
        std::string acc = override;
        size_t start = 0;
        while (start <= acc.size()) {
            size_t sep = acc.find(':', start);
            std::string dir = (sep == std::string::npos) ? acc.substr(start) : acc.substr(start, sep - start);
            if (!dir.empty() && is_dir(dir)) dirs.push_back(dir);
            if (sep == std::string::npos) break;
            start = sep + 1;
        }
        return dirs;
    }
    Json cfg = read_json_or(settings_file(), Json::object());
    const Json* installs = cfg.find("installs");
    if (installs && installs->is_array())
        for (const auto& item : installs->a)
            if (item.is_string()) dirs.push_back(item.as_string());
    dirs.push_back(home_dir() + "/.local/share/strata/install");
    std::vector<std::string> out;
    std::set<std::string> seen;
    for (const auto& d : dirs) {
        if (is_dir(d) && seen.insert(d).second) out.push_back(d);
    }
    return out;
}

// --- descricao de um run config ----------------------------------------------
static std::vector<std::string> model_files(const Json& cfg) {
    std::vector<std::string> files;
    const Json* own = cfg.find("own_gguf_files");
    if (own && own->is_object()) {
        for (const char* key : {"shard1", "shard2", "mmproj"}) {
            const Json* v = own->find(key);
            if (v && v->is_string() && !v->as_string().empty()) files.push_back(v->as_string());
        }
    }
    return files;
}

static std::vector<std::string> backup_files(const std::string& path) {
    std::vector<std::string> out;
    std::string dir = parent_dir(path);
    std::string name = file_name(path);
    std::string prefix = name + ".bak";
    for (const auto& candidate : list_dir_sorted(dir)) {
        if (candidate.rfind(prefix, 0) == 0 && is_file(dir + "/" + candidate))
            out.push_back(candidate);
    }
    return out;
}

static bool under_home(const std::string& path) {
    std::string resolved = resolve_path(path);
    std::string home = resolve_path(home_dir());
    if (resolved == home) return true;
    return resolved.rfind(home + "/", 0) == 0;
}

static bool is_ancestor(const std::string& ancestor, const std::string& path) {
    // ancestor in path.parents
    return path.rfind(ancestor + "/", 0) == 0 && path != ancestor;
}

std::string components_dir() {
    const char* env = getenv("STRATA_COMPONENTS_DIR");
    if (env && *env) return env;
    return home_dir() + "/.local/share/strata/components";
}

static std::vector<std::string> weight_dirs(const std::string& config_path) {
    Json cfg = read_json_or(config_path, Json::object());
    std::vector<std::string> args;
    const Json* a = cfg.find("args");
    if (a && a->is_array()) for (const auto& item : a->a) args.push_back(item.to_display());
    std::vector<std::string> found;
    for (const auto& flag : WEIGHT_FLAGS) {
        std::string value = arg_value(args, {flag});
        if (value.empty()) continue;
        std::string spot = expanduser(value);
        if (is_file(spot)) found.push_back(parent_dir(spot));
        else if (is_dir(spot)) found.push_back(spot);
    }
    const Json* own = cfg.find("own_gguf_files");
    if (own && own->is_object()) {
        for (const char* key : {"shard1", "shard2", "mmproj"}) {
            const Json* v = own->find(key);
            if (v && v->is_string() && !v->as_string().empty()) {
                std::string spot = expanduser(v->as_string());
                if (is_file(spot)) found.push_back(parent_dir(spot));
            }
        }
    }
    // resolve, dedup, ordena por profundidade
    std::vector<std::string> out;
    for (auto spot : found) {
        std::string resolved = resolve_path(spot);
        if (!is_dir(resolved)) continue;
        if (std::find(out.begin(), out.end(), resolved) == out.end()) out.push_back(resolved);
    }
    auto depth = [](const std::string& p) {
        size_t n = 0;
        for (char c : p) if (c == '/') ++n;
        return n;
    };
    std::stable_sort(out.begin(), out.end(), [&](const std::string& a, const std::string& b) {
        return depth(a) < depth(b);
    });
    std::vector<std::string> top;
    for (const auto& spot : out) {
        bool covered = false;
        for (const auto& t : top)
            if (spot == t || is_ancestor(t, spot)) { covered = true; break; }
        if (!covered) top.push_back(spot);
    }
    return top;
}

static std::string weights_guard(const std::vector<std::string>& dirs,
                                 const std::vector<Json>& others) {
    std::string home = resolve_path(home_dir());
    std::string config_dir = resolve_path(home_dir() + "/.config/strata");
    std::string share = resolve_path(home_dir() + "/.local/share/strata");
    std::string components = resolve_path(components_dir());
    for (const auto& spot : dirs) {
        if (!under_home(spot)) return "a pasta " + spot + " esta fora da sua pasta pessoal";
        if (spot == home) return "a pasta apontada e a sua pasta pessoal inteira";
        for (const auto& block : {config_dir, share, components}) {
            if (spot == block || is_ancestor(block, spot))
                return "a pasta " + spot + " faz parte da instalacao do proprio Strata";
        }
    }
    for (const auto& other : others) {
        const Json* files = other.find("files");
        std::vector<std::string> keep;
        if (files) {
            const Json* pack = files->find("pack");
            if (pack && !pack->is_null()) keep.push_back(pack->to_display());
            const Json* shards = files->find("shards");
            if (shards && shards->is_array())
                for (const auto& s : shards->a) if (!s.is_null()) keep.push_back(s.to_display());
        }
        for (auto raw : keep) {
            if (raw.empty()) continue;
            std::string keep_path = resolve_path(expanduser(raw));
            for (const auto& spot : dirs) {
                if (keep_path == spot || is_ancestor(spot, keep_path)) {
                    std::string who = other.has("id") ? other["id"].to_display() : "";
                    if (who.empty() && other.has("display")) who = other["display"].to_display();
                    if (who.empty()) who = "outro modelo";
                    return "a pasta " + spot + " tambem guarda arquivos de outro modelo (" + who
                         + "): apague so o que e deste modelo";
                }
            }
        }
    }
    return "";
}

static std::string weights_in_use(const std::vector<std::string>& dirs) {
    std::vector<std::string> marks;
    for (const auto& spot : dirs) marks.push_back(spot + "/");
    DIR* proc = opendir("/proc");
    if (!proc) return "";
    std::vector<std::string> pids;
    struct dirent* ent;
    while ((ent = readdir(proc)) != nullptr) {
        std::string name = ent->d_name;
        if (!name.empty() && all_of(name.begin(), name.end(), ::isdigit)) pids.push_back(name);
    }
    closedir(proc);
    std::sort(pids.begin(), pids.end());
    for (const auto& pid : pids) {
        std::string fd_dir = "/proc/" + pid + "/fd";
        DIR* fds = opendir(fd_dir.c_str());
        if (!fds) continue;
        while ((ent = readdir(fds)) != nullptr) {
            std::string name = ent->d_name;
            if (name == "." || name == "..") continue;
            char buf[PATH_MAX];
            ssize_t n = readlink((fd_dir + "/" + name).c_str(), buf, sizeof(buf) - 1);
            if (n <= 0) continue;
            buf[n] = '\0';
            std::string target = buf;
            for (const auto& mark : marks) {
                if (target.rfind(mark, 0) == 0) {
                    closedir(fds);
                    return "o processo " + pid + " esta com " + target + " aberto (modelo rodando)";
                }
            }
        }
        closedir(fds);
    }
    return "";
}

Json describe(const std::string& path) {
    std::string name = file_name(path);
    if (name.rfind("strata-", 0) != 0 || name.size() < 6
        || name.compare(name.size() - 5, 5, ".json") != 0)
        return Json::null();
    // o sufixo só existe em nomes com 19+ chars; sem esta guarda um nome curto
    // (ex.: run-config "strata-x.json") estoura std::out_of_range no compare()
    if (name.size() >= 19 && name.compare(name.size() - 19, 19, ".shared-settings.json") == 0)
        return Json::null();
    Json cfg = read_json(path);
    if (!cfg.is_object() || cfg["exe"].is_null()) return Json::null();
    std::vector<std::string> args;
    const Json* a = cfg.find("args");
    if (a && a->is_array()) for (const auto& item : a->a) args.push_back(item.to_display());
    std::vector<std::string> files = model_files(cfg);
    std::string pack = arg_value(args, {"--pack"});
    const Json* tokenizer = cfg.find("tokenizer");
    std::string tok = (tokenizer && !tokenizer->is_null()) ? tokenizer->to_display() : "";
    long long size = 0;
    for (const auto& f : files) {
        long long s = file_size(f);
        if (s > 0) size += s;
    }
    bool custom = cfg["custom"].is_bool() && cfg["custom"].as_bool();
    if (custom && cfg["custom_bytes"].is_int() && cfg["custom_bytes"].as_int() > 0)
        size = cfg["custom_bytes"].as_int();
    bool ready;
    auto exists = [](const std::string& p) { return is_file(p) || is_dir(p); };
    if (!pack.empty()) {
        ready = is_dir(pack) && !tok.empty() && exists(tok);
        if (ready) for (const auto& f : files) if (!exists(f)) { ready = false; break; }
    } else {
        ready = !tok.empty() && exists(tok);
    }
    std::string context = arg_value(args, CONTEXT_FLAGS);
    std::string kv = arg_value(args, {"--kv"});
    std::string model_id = name.substr(7, name.size() - 12);

    std::vector<std::string> wdirs = weight_dirs(path);
    Json weights = Json::object();
    Json wdirs_json = Json::array();
    for (const auto& d : wdirs) wdirs_json.a.push_back(Json::string(d));
    weights.set("dirs", std::move(wdirs_json));
    weights.set("deletable", Json::boolean(!wdirs.empty()));
    weights.set("blocked", Json::string(wdirs.empty() ? "" : weights_guard(wdirs, {})));
    const Json* csource = cfg.find("custom_source");
    weights.set("source", Json::string((csource && !csource->is_null()) ? csource->to_display() : ""));

    Json settings = Json::object();
    bool digits = !context.empty();
    for (char c : context) if (c < '0' || c > '9') { digits = false; break; }
    long long ctx_val = 0;
    if (digits) {
        // strtoll em vez de stoll: run config a mao com numero gigante nao pode lancar
        errno = 0;
        ctx_val = std::strtoll(context.c_str(), nullptr, 10);
        if (errno == ERANGE) ctx_val = LLONG_MAX;
    }
    settings.set("context", digits ? Json::integer(ctx_val) : Json::null());
    settings.set("kv", Json::string(kv.empty() ? "auto" : kv));
    settings.set("kv_resident", Json::string(arg_value(args, {"--kv-resident"})));
    settings.set("prefill", Json::string(arg_value(args, {"--prefill"})));
    settings.set("parallel", Json::string(arg_value(args, {"--parallel"})));
    settings.set("vram_reserve", Json::string(arg_value(args, {"--vram-reserve-mib"})));
    long long port = (cfg["port"].is_int()) ? cfg["port"].as_int() : 0;
    settings.set("port", Json::integer(port ? port : 8080));
    settings.set("vision", Json::boolean(has_arg(args, "--vision")));
    settings.set("spec", Json::string(arg_value(args, {"--spec"})));
    const Json* mtp = cfg.find("qwen4_mtp_mode");
    std::string mtp_s = (mtp && !mtp->is_null()) ? mtp->to_display() : "";
    settings.set("mtp", Json::string(mtp_s.empty() ? "auto" : mtp_s));
    const Json* mtp_spec = cfg.find("qwen4_mtp_spec");
    settings.set("mtp_spec", mtp_spec ? *mtp_spec : Json::null());
    const Json* log = cfg.find("log");
    settings.set("log", log ? *log : Json::null());
    auto str_or_empty = [&](const char* key) -> Json {
        const Json* v = cfg.find(key);
        return Json::string((v && !v->is_null()) ? v->to_display() : "");
    };
    settings.set("drafting", str_or_empty("drafting"));
    settings.set("thinking", str_or_empty("thinking"));
    settings.set("effort", str_or_empty("effort"));

    Json files_json = Json::object();
    files_json.set("pack", pack.empty() ? Json::null() : Json::string(pack));
    files_json.set("tokenizer", tokenizer ? *tokenizer : Json::null());
    Json shards = Json::array();
    for (const auto& f : files) shards.a.push_back(Json::string(f));
    files_json.set("shards", std::move(shards));

    Json out = Json::object();
    out.set("id", Json::string(model_id));
    out.set("path", Json::string(path));
    const Json* model_name = cfg.find("model_name");
    out.set("alias", Json::string((model_name && !model_name->is_null() && !model_name->to_display().empty())
                                  ? model_name->to_display() : name));
    std::string display;
    const Json* display_name = cfg.find("display_name");
    if (custom && display_name && !display_name->is_null() && !display_name->to_display().empty())
        display = display_name->to_display();
    else if (model_name && !model_name->is_null() && !model_name->to_display().empty())
        display = model_name->to_display();
    else
        display = name;
    out.set("display", Json::string(display));
    out.set("custom", Json::boolean(custom));
    std::string base_family = cfg["base_family"].is_null() ? "" : cfg["base_family"].to_display();
    std::string base_model = cfg["base_model"].is_null() ? "" : cfg["base_model"].to_display();
    std::string base = base_family.empty() ? base_model : (base_family + " " + base_model);
    {   // strip
        size_t b = base.find_first_not_of(" \t");
        size_t e = base.find_last_not_of(" \t");
        base = (b == std::string::npos) ? "" : base.substr(b, e - b + 1);
    }
    out.set("base", Json::string(base));
    out.set("arch", cfg["arch"].is_null() ? Json::null() : cfg["arch"]);
    out.set("backend", cfg["backend"].is_null() ? Json::null() : cfg["backend"]);
    out.set("ready", Json::boolean(ready));
    out.set("bytes", size > 0 ? Json::integer(size) : Json::null());
    out.set("issues", Json::array());
    out.set("settings", std::move(settings));
    out.set("files", std::move(files_json));
    const Json* cs = cfg.find("custom_source");
    out.set("custom_source", Json::string((cs && !cs->is_null()) ? cs->to_display() : ""));
    out.set("weights", std::move(weights));
    out.set("extra", catalog::extras_of(cfg));
    Json backups = Json::array();
    for (const auto& b : backup_files(path)) backups.a.push_back(Json::string(b));
    out.set("backups", std::move(backups));
    return out;
}

std::vector<Json> list_models() {
    std::vector<Json> out;
    std::set<std::string> seen;
    for (const auto& folder : install_dirs()) {
        for (const auto& path : glob_prefix(folder, "strata-")) {
            Json item = describe(path);
            if (!item.is_null()) {
                std::string id = item["id"].to_display();
                if (seen.insert(id).second) out.push_back(std::move(item));
            }
        }
    }
    // segunda passada: a guarda dos pesos precisa dos irmaos ja descritos
    for (auto& item : out) {
        Json* weights = const_cast<Json*>(item.find("weights"));
        if (!weights) continue;
        const Json* dirs = weights->find("dirs");
        if (!dirs || dirs->a.empty()) continue;
        const Json* blocked = weights->find("blocked");
        if (blocked && !blocked->is_null() && !blocked->to_display().empty()) continue;
        std::vector<std::string> wdirs;
        for (const auto& d : dirs->a) wdirs.push_back(d.to_display());
        std::string id = item["id"].to_display();
        std::vector<Json> others;
        for (const auto& other : out)
            if (other["id"].to_display() != id) others.push_back(other);
        std::string blocked_msg = weights_guard(wdirs, others);
        if (!blocked_msg.empty()) {
            weights->set("blocked", Json::string(blocked_msg));
            weights->set("deletable", Json::boolean(false));
        }
    }
    return out;
}

std::string model_path(const std::string& model_id) {
    std::string want = "strata-" + model_id + ".json";
    for (const auto& folder : install_dirs()) {
        for (const auto& name : list_dir_sorted(folder))
            if (name == want) return folder + "/" + name;
    }
    return "";
}


// --- restaurar ajustes do backup mais antigo ---------------------------------
Json restore_from_backup(const std::string& model_id) {
    std::string path = model_path(model_id);
    Json out = Json::object();
    if (path.empty()) {
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string("modelo nao encontrado nesta instalacao"));
        return out;
    }
    std::vector<std::pair<std::string, std::string>> own;   // (carimbo, caminho)
    for (const auto& name : backup_files(path)) {
        size_t pos = name.rfind(".bak-");
        if (pos != std::string::npos)
            own.emplace_back(name.substr(pos + 5), parent_dir(path) + "/" + name);
    }
    std::string plain = path + ".bak";
    std::string source;
    if (!own.empty()) {
        std::stable_sort(own.begin(), own.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        source = own[0].second;                    // o mais antigo = anterior as edicoes
    } else if (is_file(plain)) {
        source = plain;
    }
    if (source.empty()) {
        out.set("ok", Json::boolean(false));
        out.set("code", Json::integer(2));
        out.set("error", Json::string(
            "este modelo ainda nao tem backup de configuracao (esta tela nunca gravou nada nele), "
            "entao os valores atuais ja sao os originais. Nada foi alterado."));
        return out;
    }
    Json cfg = read_json(source);
    if (!cfg.is_object() || cfg["exe"].is_null()) {
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string("o backup " + file_name(source) + " esta ilegivel; nada foi alterado"));
        return out;
    }
    std::string kept = backup(path);
    if (!write_json(path, cfg)) {
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string("falha ao gravar o run config restaurado"));
        return out;
    }
    out.set("ok", Json::boolean(true));
    out.set("restored_from", Json::string(source));
    out.set("current_saved_as", kept.empty() ? Json::null() : Json::string(kept));
    out.set("note", Json::string("ajustes restaurados de " + file_name(source)));
    return out;
}

// --- "remover da lista" e apagar o modulo ------------------------------------
static const std::string MODEL_QUARANTINE = ".strataui-removed";

static std::string model_quarantine_dir(const std::string& install) {
    return install + "/" + MODEL_QUARANTINE + "/models";
}

static std::string config_model_id(const std::string& name) {
    std::string stem = name;
    if (stem.size() >= 5 && stem.compare(stem.size() - 5, 5, ".json") == 0)
        stem = stem.substr(0, stem.size() - 5);
    if (stem.rfind("strata-", 0) == 0) return stem.substr(7);
    return stem;
}

static void sweep_model_quarantine(const std::string& base) {
    // se nao sobrou run config nenhum, tira as pastas vazias
    std::vector<std::string> folders{base, parent_dir(base)};
    for (const auto& folder : folders) {
        if (!is_dir(folder)) continue;
        bool empty = true;
        DIR* d = opendir(folder.c_str());
        if (d) {
            struct dirent* ent;
            while ((ent = readdir(d)) != nullptr) {
                std::string name = ent->d_name;
                if (name != "." && name != "..") { empty = false; break; }
            }
            closedir(d);
        }
        if (empty) rmdir(folder.c_str());
    }
}

static Json quarantine_model(const std::string& config) {
    Json out = Json::object();
    if (!is_file(config)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string("o run config desse modelo nao existe mais: nada foi movido"));
        return out;
    }
    std::string install = parent_dir(config);
    std::string spot = model_quarantine_dir(install) + "/" + file_name(config);
    if (is_file(spot) || is_dir(spot)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string("ja existe um run config guardado com este nome (" + spot
                                      + "). Restaure ou apague esse antes de remover de novo: nada foi movido"));
        return out;
    }
    mkdir_parents(parent_dir(spot));
    if (::rename(config.c_str(), spot.c_str()) != 0) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(500));
        out.set("error", Json::string(std::string("nada foi movido: ") + std::strerror(errno)));
        return out;
    }
    out.set("ok", Json::boolean(true));
    out.set("quarantine", Json::string(spot));
    out.set("config", Json::string(config));
    out.set("install", Json::string(install));
    return out;
}

std::vector<Json> list_removed_models() {
    std::vector<Json> rows;
    for (const auto& folder : install_dirs()) {
        for (const auto& path : glob_json(model_quarantine_dir(folder))) {
            std::string name = file_name(path);
            if (name.size() >= 19 && name.compare(name.size() - 19, 19, ".shared-settings.json") == 0)
                continue;
            Json cfg = read_json_or(path, Json::object());
            bool custom = cfg["custom"].is_bool() && cfg["custom"].as_bool();
            std::string display;
            const Json* display_name = cfg.find("display_name");
            const Json* model_name = cfg.find("model_name");
            if (custom && display_name && !display_name->is_null() && !display_name->to_display().empty())
                display = display_name->to_display();
            else if (model_name && !model_name->is_null() && !model_name->to_display().empty())
                display = model_name->to_display();
            else
                display = name;
            Json row = Json::object();
            row.set("id", Json::string(config_model_id(name)));
            row.set("display", Json::string(display));
            row.set("custom", Json::boolean(custom));
            row.set("install", Json::string(folder));
            row.set("config", Json::string(path));
            row.set("original", Json::string(folder + "/" + name));
            row.set("saved_at", Json::real(file_mtime(path)));
            const Json* cb = cfg.find("custom_bytes");
            row.set("bytes", (cb && cb->is_int()) ? *cb : Json::null());
            rows.push_back(std::move(row));
        }
    }
    return rows;
}

Json restore_model(const std::string& model_id) {
    Json out = Json::object();
    std::string mid = model_id;
    size_t b = mid.find_first_not_of(" \t\r\n");
    size_t e = mid.find_last_not_of(" \t\r\n");
    mid = (b == std::string::npos) ? "" : mid.substr(b, e - b + 1);
    if (!model_id_ok(mid)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(400));
        out.set("error", Json::string("id de modelo invalido"));
        return out;
    }
    for (const auto& folder : install_dirs()) {
        std::string base = model_quarantine_dir(folder);
        std::string spot;
        for (const auto& path : glob_json(base))
            if (config_model_id(file_name(path)) == mid) { spot = path; break; }
        if (spot.empty() || !is_file(spot)) continue;
        std::string name = file_name(spot);
        std::string dest = folder + "/" + name;
        if (is_file(dest) || is_dir(dest)) {
            out.set("ok", Json::boolean(false));
            out.set("http_status", Json::integer(409));
            out.set("error", Json::string("ja existe um modelo com este id na lista (" + dest
                                          + "). Tire da lista esse antes de restaurar: nada foi movido"));
            return out;
        }
        if (::rename(spot.c_str(), dest.c_str()) != 0) {
            out.set("ok", Json::boolean(false));
            out.set("http_status", Json::integer(500));
            out.set("error", Json::string(std::string("nada foi movido: ") + std::strerror(errno)));
            return out;
        }
        sweep_model_quarantine(parent_dir(spot));
        out.set("ok", Json::boolean(true));
        out.set("restored", Json::string(mid));
        out.set("path", Json::string(dest));
        out.set("note", Json::string(
            "modelo de volta a lista, com os mesmos ajustes de antes; o Strata passa a mostra-lo no "
            "proximo `models list` / `strata launch`."));
        return out;
    }
    out.set("ok", Json::boolean(false));
    out.set("http_status", Json::integer(409));
    out.set("error", Json::string("'" + mid
        + "' nao esta entre os modelos fora da lista (talvez ja tenha sido restaurado ou apagado): "
          "nada foi movido"));
    return out;
}

Json purge_removed_model(const std::string& model_id, const std::string& typed) {
    Json out = Json::object();
    std::string mid = model_id;
    size_t b = mid.find_first_not_of(" \t\r\n");
    size_t e = mid.find_last_not_of(" \t\r\n");
    mid = (b == std::string::npos) ? "" : mid.substr(b, e - b + 1);
    if (!model_id_ok(mid)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(400));
        out.set("error", Json::string("id de modelo invalido"));
        return out;
    }
    Json row;
    for (const auto& r : list_removed_models())
        if (r["id"].to_display() == mid) { row = r; break; }
    if (row.is_null()) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string("'" + mid
            + "' nao esta entre os modelos fora da lista (talvez ja tenha sido restaurado ou apagado): "
              "nada foi apagado"));
        return out;
    }
    if (!typed_ok(typed, {row["id"].to_display(), row["display"].to_display()})) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(400));
        out.set("error", Json::string("para apagar de vez, digite o id (" + row["id"].to_display()
            + ") ou o nome que aparece na lista. Nada foi apagado."));
        return out;
    }
    std::string spot = row["config"].to_display();
    struct stat st;
    if (lstat(spot.c_str(), &st) == 0 && S_ISLNK(st.st_mode)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string("esse run config e um link: nada foi apagado"));
        return out;
    }
    std::string spot_parent = parent_dir(spot);
    if (file_name(spot_parent) != "models" || file_name(parent_dir(spot_parent)) != MODEL_QUARANTINE) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string("esse caminho esta fora da quarentena: nada foi apagado"));
        return out;
    }
    std::string name = file_name(spot);
    if (name.size() >= 19 && name.compare(name.size() - 19, 19, ".shared-settings.json") == 0) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string(
            "esse arquivo guarda ajustes compartilhados de varios modelos, entao ele nao e apagado aqui"));
        return out;
    }
    if (!is_file(spot)) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("error", Json::string("esse run config ja nao esta no disco: nada foi apagado"));
        return out;
    }
    if (unlink(spot.c_str()) != 0) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(500));
        out.set("error", Json::string(std::string("nada foi apagado: ") + std::strerror(errno)));
        return out;
    }
    sweep_model_quarantine(spot_parent);
    out.set("ok", Json::boolean(true));
    out.set("purged", Json::string(mid));
    out.set("path", Json::string(spot));
    out.set("note", Json::string(
        "run config apagado do disco: o modelo saiu de \"Fora da lista\" e nao volta mais por "
        "Restaurar. Os pesos e o pack compartilhado nunca sao tocados por esta tela."));
    return out;
}

static Json delete_dirs(const std::vector<std::string>& dirs) {
    Json out = Json::object();
    Json deleted = Json::array();
    Json failed = Json::array();
    long long freed = 0;
    for (const auto& spot : dirs) {
        long long size = walk_bytes(spot);
        std::string aside = parent_dir(spot) + "/.deleting-" + random_hex4();
        if (::rename(spot.c_str(), aside.c_str()) != 0) {
            failed.a.push_back(Json::string(spot + ": " + std::strerror(errno)));
            continue;
        }
        remove_tree(aside);
        freed += size;
        deleted.a.push_back(Json::string(spot));
    }
    out.set("deleted", std::move(deleted));
    out.set("failed", std::move(failed));
    out.set("freed_bytes", Json::integer(freed));
    return out;
}

Json remove_model(const std::string& model_id, const std::string& mode_in, bool force,
                  const std::string& typed) {
    Json out = Json::object();
    std::string mode = lower_strip(mode_in);
    if (mode.empty()) mode = "unlist";
    if (mode != "unlist" && mode != "delete") {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(400));
        out.set("error", Json::string("modo invalido (use 'unlist' ou 'delete')"));
        return out;
    }
    std::vector<Json> all = list_models();
    Json model;
    for (const auto& m : all)
        if (m["id"].to_display() == model_id) { model = m; break; }
    if (model.is_null()) {
        out.set("ok", Json::boolean(false));
        out.set("http_status", Json::integer(409));
        out.set("code", Json::integer(5));
        out.set("error", Json::string("o modelo '" + model_id
            + "' nao esta na lista agora, entao nao ha o que remover: o run config dele nao existe "
              "mais. Nada foi apagado por esta tela."));
        return out;
    }
    std::string config = model["path"].to_display();
    std::vector<std::string> dirs = weight_dirs(config);
    if (mode == "delete") {
        if (dirs.empty()) {
            out.set("ok", Json::boolean(false));
            out.set("http_status", Json::integer(409));
            out.set("error", Json::string(
                "nao encontrei no disco as pastas dos pesos deste modelo (o run config aponta para "
                "arquivos que nao existem agora). Nada foi apagado: tirar da lista, que e reversivel, "
                "continua funcionando."));
            return out;
        }
        std::vector<Json> others;
        for (const auto& m : all)
            if (m["id"].to_display() != model_id) others.push_back(m);
        std::string blocked = weights_guard(dirs, others);
        if (!blocked.empty()) {
            out.set("ok", Json::boolean(false));
            out.set("http_status", Json::integer(409));
            out.set("error", Json::string(blocked + ". Nada foi apagado."));
            return out;
        }
        std::string busy = weights_in_use(dirs);
        if (!busy.empty()) {
            out.set("ok", Json::boolean(false));
            out.set("http_status", Json::integer(409));
            out.set("blocked_code", Json::string("in_use"));
            out.set("error", Json::string(busy
                + ". Pare o modelo no cartao 'Carregar o modelo' (botao Parar motor) ou com Ctrl+C no "
                  "terminal onde ele roda e repita: nada foi apagado."));
            return out;
        }
        if (!force) {
            out.set("ok", Json::boolean(false));
            out.set("http_status", Json::integer(409));
            out.set("blocked_code", Json::string("weights"));
            out.set("error", Json::string("apagar os pesos e definitivo ("
                + size_text(model["bytes"].is_null() ? 0 : (double)model["bytes"].as_int())
                + " em " + std::to_string(dirs.size())
                + " pasta(s)). Para confirmar, digite o id do modelo (" + model_id
                + "). Nada foi apagado."));
            return out;
        }
        if (!typed_ok(typed, {model_id, model["display"].to_display()})) {
            out.set("ok", Json::boolean(false));
            out.set("http_status", Json::integer(400));
            out.set("error", Json::string("a confirmacao nao confere: digite o id do modelo ("
                + model_id + ") ou o nome que aparece na tela, como preferir. Nada foi apagado."));
            return out;
        }
    }
    Json moved = quarantine_model(config);
    if (!moved["ok"].as_bool()) return moved;   // nada foi movido nem apagado
    out.set("ok", Json::boolean(true));
    out.set("mode", Json::string(mode));
    out.set("id", Json::string(model_id));
    out.set("unlisted", Json::boolean(true));
    out.set("quarantine", moved["quarantine"]);
    out.set("config", moved["config"]);
    if (mode == "unlist") {
        out.set("note", Json::string(
            "modelo saiu da lista: o run config foi guardado em \"Fora da lista\" e volta com "
            "\"Restaurar\". Os pesos continuam no disco, intactos."));
        return out;
    }
    std::vector<std::string> existing;
    for (const auto& d : dirs) if (is_dir(d)) existing.push_back(d);
    Json gone = delete_dirs(existing);
    out.set("deleted", gone["deleted"]);
    out.set("freed_bytes", gone["freed_bytes"]);
    long long freed = gone["freed_bytes"].as_int();
    size_t n_deleted = gone["deleted"].a.size();
    if (!gone["failed"].a.empty()) {
        out.set("failed", gone["failed"]);
        out.set("note", Json::string("modelo saiu da lista (o run config fica em \"Fora da lista\") e "
            + std::to_string(n_deleted) + " pasta(s) de pesos foram apagadas ("
            + size_text((double)freed) + "), mas " + std::to_string(gone["failed"].a.size())
            + " nao puderam ser apagadas (veja 'failed')"));
    } else {
        out.set("note", Json::string("modelo removido da lista e do disco: " + size_text((double)freed)
            + " liberados em " + std::to_string(n_deleted)
            + " pasta(s). O pack compartilhado com outros modelos, a pasta de origem do import e o "
              "run config (guardado em \"Fora da lista\") nao foram tocados"));
    }
    return out;
}
}  // namespace strata