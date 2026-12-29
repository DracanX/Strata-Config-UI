// api.cpp — endpoints do StrataUI chamando o domínio diretamente (porta de main.cpp, sem HTTP).
#include "api.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <spawn.h>

extern char **environ;  // usado pelo posix_spawnp

#include "../src/catalog.hpp"

using namespace sjson;
using namespace strata;

namespace api {

namespace {

bool py_truthy(const Json& v) {
    switch (v.type) {
        case Json::Type::Null: return false;
        case Json::Type::Bool: return v.b;
        case Json::Type::Int: return v.i != 0;
        case Json::Type::Double: return v.d != 0.0;
        case Json::Type::String: return !v.s.empty();
        case Json::Type::Array: return !v.a.empty();
        case Json::Type::Object: return !v.o.empty();
    }
    return false;
}

std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

// str(Path(x)): colapsa barras repetidas e tira a barra final (exceto na raiz)
std::string py_path_norm(const std::string& p) {
    bool abs = !p.empty() && p[0] == '/';
    std::vector<std::string> parts;
    std::string cur;
    for (char c : p) {
        if (c == '/') { if (!cur.empty()) { parts.push_back(cur); cur.clear(); } }
        else cur += c;
    }
    if (!cur.empty()) parts.push_back(cur);
    std::string out;
    for (const auto& s : parts) { out += '/'; out += s; }
    if (abs) { if (out.empty()) out = "/"; }
    else if (out.empty()) out = ".";
    return out;
}

Json find_model(const std::string& model_id) {
    for (const auto& m : list_models())
        if (m["id"].to_display() == model_id) return m;
    return Json::null();
}

Json cmd_result_json(const CmdResult& res) {
    if (!res.error.empty() && res.code < 0) {
        Json out = Json::object();
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string(res.error));
        return out;
    }
    Json out = Json::object();
    out.set("ok", Json::boolean(res.ok));
    out.set("code", Json::integer(res.code));
    out.set("text", Json::string(res.text));
    out.set("json", res.has_json ? res.json : Json::null());
    return out;
}

}  // namespace

Json err_msg(const std::string& message) {
    Json out = Json::object();
    out.set("ok", Json::boolean(false));
    out.set("error", Json::string(message));
    return out;
}

bool jtrue(const Json& j, const char* key) {
    const Json* v = j.find(key);
    return v && v->is_bool() && v->as_bool();
}

// --- GET -------------------------------------------------------------------------

Json state() {
    Json settings = read_json(settings_file());
    if (!settings.is_object()) settings = Json::object();
    Json st = read_json(state_file());
    if (!st.is_object()) st = Json::object();
    Json serving = st["serving"];
    if (!serving.is_object()) serving = Json::object();

    Json out = Json::object();
    out.set("ok", Json::boolean(true));
    {
        Json arr = Json::array();
        for (const auto& m : list_models()) arr.a.push_back(m);
        out.set("models", arr);
    }
    out.set("catalog", catalog::catalog_view());
    {
        Json arr = Json::array();
        for (const auto& m : list_removed_models()) arr.a.push_back(m);
        out.set("removed_models", arr);
    }
    Json global = Json::object();
    const Json* data_dir = settings.find("data_dir");
    global.set("data_dir", Json::string((data_dir && py_truthy(*data_dir)) ? data_dir->to_display() : ""));
    Json installs = Json::array();
    for (const auto& d : install_dirs()) installs.a.push_back(Json::string(d));
    global.set("installs", installs);
    global.set("settings_file", Json::string(settings_file()));
    global.set("ui_language", Json::string(ui_language()));
    const Json* api_key = serving.find("apiKey");
    global.set("api_key", Json::boolean(api_key && py_truthy(*api_key)));
    const Json* other = serving.find("otherDevices");
    global.set("other_devices", Json::boolean(other && py_truthy(*other)));
    out.set("global", global);
    out.set("strata", Json::string(strata_exe()));
    out.set("job", job_status());
    out.set("engines", list_engines(false));
    out.set("serve", serve_status());
    return out;
}

// idioma da interface gravado no settings global; "pt" é o padrão.
std::string ui_language() {
    Json settings = read_json(settings_file());
    if (settings.is_object()) {
        const Json* v = settings.find("ui_language");
        if (v && v->is_string()) {
            std::string lang = v->as_string();
            if (lang == "pt" || lang == "en") return lang;
        }
    }
    return "pt";
}

Json engines(bool force) { return list_engines(force); }

Json serve() { return serve_status(); }

Json profiles() {
    Json out = Json::object();
    out.set("ok", Json::boolean(true));
    Json arr = Json::array();
    for (const auto& p : list_profiles()) arr.a.push_back(p);
    out.set("profiles", arr);
    out.set("dir", Json::string(runtime_dir() + "/profiles"));
    return out;
}

Json job() { return job_status(); }

Json doctor() {
    std::string exe = strata_exe();
    if (exe.empty()) return err_msg("comando strata nao encontrado");
    return cmd_result_json(run_cmd({exe, "doctor", "--json"}, 120));
}

Json logs(int lines) { return log_tail(lines); }

// --- POST: modelos ----------------------------------------------------------------

Json save(const std::string& id, const Json& settings) {
    if (!model_id_ok(id)) return err_msg("id invalido");
    return save_settings(id, settings);
}

Json preview(const std::string& id, const Json& settings) {
    if (!model_id_ok(id)) return err_msg("id invalido");
    return preview_settings(id, settings);
}

Json model_restore(const std::string& id) {
    if (!model_id_ok(id)) return err_msg("id invalido");
    return restore_model(id);
}

Json model_purge(const std::string& id, const std::string& typed) {
    return purge_removed_model(id, typed);
}

Json model_remove(const std::string& id, const std::string& mode, bool force, const std::string& typed) {
    if (!model_id_ok(id)) return err_msg("id invalido");
    if (find_model(id).is_null()) {
        Json out = Json::object();
        out.set("ok", Json::boolean(false));
        out.set("code", Json::integer(5));
        out.set("error", Json::string(
            "o modelo '" + id
            + "' nao esta na lista agora, entao nao ha o que fazer: "
              "o run config dele nao existe mais (removido antes ou desregistrado por um reset "
              "do proprio Strata). Nada foi apagado por esta tela."));
        return out;
    }
    return remove_model(id, mode.empty() ? "unlist" : mode, force, typed);
}

Json model_reset(const std::string& id, bool deep) {
    if (!model_id_ok(id)) return err_msg("id invalido");
    if (find_model(id).is_null()) {
        Json out = Json::object();
        out.set("ok", Json::boolean(false));
        out.set("code", Json::integer(5));
        out.set("error", Json::string(
            "o modelo '" + id
            + "' nao esta na lista agora, entao nao ha o que fazer: "
              "o run config dele nao existe mais (removido antes ou desregistrado por um reset "
              "do proprio Strata). Nada foi apagado por esta tela."));
        return out;
    }
    if (deep) {
        std::string exe = strata_exe();
        if (exe.empty()) return err_msg("comando strata nao encontrado");
        CmdResult res = humanize(run_cmd({exe, "models", "reset", id, "--yes", "--output", "json"}, 180));
        Json out = Json::object();
        out.set("ok", Json::boolean(res.ok));
        if (res.code >= 0) out.set("code", Json::integer(res.code));
        out.set("text", Json::string(res.text));
        out.set("json", res.has_json ? res.json : Json::null());
        if (!res.error.empty()) out.set("error", Json::string(res.error));
        if (res.ok)
            out.set("note", Json::string(
                "reset profundo do proprio Strata: o run config foi movido para "
                "'.reset-<data>.bak' e o modelo sai da lista ate ser preparado de "
                "novo (strata launch). Os pesos continuam em disco."));
        return out;
    }
    return restore_from_backup(id);
}

Json model_terminal_profile(const std::string& id) {
    Json model = find_model(trim(id));
    if (model.is_null()) return err_msg("este modelo nao esta na lista agora: nada foi salvo");
    std::string exe = strata_exe();
    if (exe.empty()) return err_msg("comando strata nao encontrado");
    CmdResult res = humanize(run_cmd({exe, "profile", "create", id,
                                      "--from-config", model["path"].to_display(),
                                      "--output", "json"}, 120));
    if (!res.ok) {
        std::string message = res.error;
        if (message.empty()) message = res.text;
        if (message.empty()) message = "o strata recusou o perfil";
        return err_msg(message);
    }
    Json out = Json::object();
    out.set("ok", Json::boolean(true));
    out.set("profile", Json::string(id));
    out.set("result", (res.has_json && py_truthy(res.json)) ? res.json : Json::string(res.text));
    Json commands = Json::object();
    commands.set("start", Json::string("strata runtime start --profile " + id));
    commands.set("status", Json::string("strata runtime status --profile " + id));
    commands.set("stop", Json::string("strata runtime stop --profile " + id));
    out.set("commands", commands);
    return out;
}

// --- POST: perfis desta tela --------------------------------------------------------

Json profile_save(const std::string& name, const std::string& id, const Json& settings) {
    return save_profile(name, settings, id);
}

Json profile_load(const std::string& name) { return load_profile(name); }

Json profile_delete(const std::string& name) { return delete_profile(name); }

// --- POST: motores --------------------------------------------------------------------

Json engine_remove(const std::string& folder, const std::string& family,
                   bool force, const std::string& typed, const std::string& mode) {
    std::string exe = strata_exe();
    if (exe.empty()) return err_msg("comando strata nao encontrado");
    return remove_engine(trim(folder), trim(family), force, typed, mode.empty() ? "unlist" : mode);
}

Json engine_restore(const std::string& family, const std::string& folder) {
    std::string exe = strata_exe();
    if (exe.empty()) return err_msg("comando strata nao encontrado");
    return restore_engine(family.empty() ? "qwen" : family, trim(folder));
}

Json engine_update(bool force) {
    std::string exe = strata_exe();
    if (exe.empty()) return err_msg("comando strata nao encontrado");
    std::vector<std::string> argv = {exe, "components", "update", "--yes", "--output", "human"};
    if (force) argv.push_back("--force");
    return job_start(argv, "atualizando o motor (strata update)");
}

// --- POST: servidor do modelo -----------------------------------------------------------

Json serve_load(const std::string& id) { return serve_start(trim(id)); }

Json serve_stop() { return strata::serve_stop(); }

// --- POST: adicionar modelo ---------------------------------------------------------------

Json add_check(const std::string& path, const std::string& family, const std::string& model) {
    std::string target = trim(path);
    if (target.empty()) return err_msg("informe um caminho");
    Json res = scan_model_files(target);
    const Json* scan = res.find("json");
    if (!scan || !scan->is_object()) return res;
    Json build = pick_build(*scan, family, model);
    Json out = Json::object();
    const Json* ok_field = scan->find("ok");
    out.set("ok", Json::boolean(ok_field ? py_truthy(*ok_field) : true));
    out.set("scan", *scan);
    const Json* builds = scan->find("builds");
    out.set("builds", (builds && builds->is_array()) ? *builds : Json::array());
    out.set("build", build);
    const Json* files = scan->find("files");
    out.set("files", (files && files->is_array()) ? *files : Json::array());
    return out;
}

Json add_install(const std::string& path, const std::string& family, const std::string& model,
                 const std::string& label, const Json& context, bool vision) {
    std::string exe = strata_exe();
    if (exe.empty()) return err_msg("comando strata nao encontrado");
    std::string source = expanduser(trim(path));
    if (!is_file(source) && !is_dir(source)) return err_msg("nao existe: " + source);
    std::string lab = trim(label);
    Json scan_res = scan_model_files(source);
    const Json* scan = scan_res.find("json");
    if (!scan || !scan->is_object()) {
        std::string message;
        const Json* err = scan_res.find("error");
        if (err) message = err->to_display();
        if (message.empty()) message = "o strata nao conseguiu ler estes arquivos";
        return err_msg(message);
    }
    Json build = pick_build(*scan, family, model);
    if (build.is_null() || !py_truthy(build["family"]) || !py_truthy(build["model"])) {
        Json out = Json::object();
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string(
            "o strata nao reconheceu estes arquivos como um modelo que ele roda; "
            "veja a verificacao (passo 1) para o que falta"));
        out.set("scan", *scan);
        return out;
    }
    if (!py_truthy(build["can_start"])) {
        Json out = Json::object();
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string(
            "os arquivos de " + build["model"].to_display()
            + " estao incompletos: a verificacao do passo 1 diz o que falta"));
        out.set("scan", *scan);
        return out;
    }
    std::string folder = source;
    const Json* files = build.find("files");
    if (files && files->is_array() && !files->a.empty()) {
        std::string first;
        const Json* fp = files->a.front().find("path");
        if (fp) first = fp->to_display();
        folder = parent_dir(first.empty() ? source : first);
    }
    std::vector<std::string> argv = add_argv(exe, source, build, lab, context, vision, folder);
    std::string job_label = "adicionando " + (lab.empty() ? build["model"].to_display() : lab);
    Json started = job_start(argv, job_label);
    if (py_truthy(started["ok"])) {
        std::string joined;
        for (size_t i = 0; i < argv.size(); ++i) { if (i) joined += ' '; joined += argv[i]; }
        started.set("command", Json::string(joined));
        Json build_info = Json::object();
        build_info.set("family", build["family"]);
        build_info.set("model", build["model"]);
        started.set("build", build_info);
    }
    return started;
}

// --- POST: global e Pastas ------------------------------------------------------------------

Json global_save(const Json& payload) {
    Json settings = read_json(settings_file());
    if (!settings.is_object()) settings = Json::object();
    if (payload.has("data_dir")) {
        std::string data_dir;
        const Json* v = payload.find("data_dir");
        if (v) data_dir = trim(v->to_display());
        data_dir = expanduser(data_dir);
        if (data_dir.empty() || data_dir[0] != '/') return err_msg("pasta de dados precisa ser absoluta");
        settings.set("data_dir", Json::string(py_path_norm(data_dir)));
        settings.set("data_dir_at", Json::real(
            std::chrono::duration_cast<std::chrono::duration<double>>(
                std::chrono::system_clock::now().time_since_epoch()).count()));
    }
    if (payload.has("ui_language")) {
        const Json* v = payload.find("ui_language");
        std::string lang = v ? trim(v->to_display()) : "";
        if (lang != "pt" && lang != "en") return err_msg("idioma da interface deve ser pt ou en");
        settings.set("ui_language", Json::string(lang));
    }
    std::string saved = backup(settings_file());
    Json result = Json::object();
    if (!write_json(settings_file(), settings)) {
        result.set("ok", Json::boolean(false));
        result.set("error", Json::string("falha ao gravar os ajustes globais"));
        return result;
    }
    result.set("ok", Json::boolean(true));
    result.set("backup", saved.empty() ? Json::null() : Json::string(saved));
    result.set("settings", Json::string(settings_file()));
    if (payload.has("api_key") || payload.has("other_devices")) {
        Json st = read_json(state_file());
        if (!st.is_object()) st = Json::object();
        Json serving = st["serving"];
        if (!serving.is_object()) serving = Json::object();
        if (payload.has("other_devices")) {
            const Json* v = payload.find("other_devices");
            serving.set("otherDevices", Json::boolean(v && py_truthy(*v)));
        }
        if (payload.has("api_key")) {
            const Json* v = payload.find("api_key");
            std::string key = (v && py_truthy(*v)) ? trim(v->to_display()) : "";
            // campo em branco mantém a chave atual (é o que o placeholder da UI promete)
            if (!key.empty()) serving.set("apiKey", Json::string(key));
        }
        st.set("serving", serving);
        std::string state_backup = backup(state_file());
        result.set("state_backup", state_backup.empty() ? Json::null() : Json::string(state_backup));
        if (!write_json(state_file(), st)) {
            result.set("ok", Json::boolean(false));
            result.set("error", Json::string("falha ao gravar o estado do servidor"));
            return result;
        }
    }
    return result;
}

Json reveal(const std::string& path) {
    std::string target = expanduser(path);
    std::string resolved = target.empty() ? py_path_norm(target) : resolve_path(target);
    if (target.empty()) {
        char cwd[4096];
        resolved = getcwd(cwd, sizeof(cwd)) ? cwd : "";
    }
    std::vector<std::string> allowed;
    for (const auto& d : install_dirs()) allowed.push_back(resolve_path(d));
    allowed.push_back(resolve_path(home_dir() + "/.strata"));
    allowed.push_back(resolve_path(home_dir() + "/Documentos"));
    bool ok = false;
    for (const auto& a : allowed) {
        // exige fronteira de pasta: ".../DocumentosExtras" nao esta dentro de ".../Documentos"
        if (!a.empty() && resolved.compare(0, a.size(), a) == 0
            && (resolved.size() == a.size() || resolved[a.size()] == '/')) { ok = true; break; }
    }
    if (!ok) return err_msg("caminho fora das pastas conhecidas");
    std::string folder = is_dir(resolved) ? resolved : parent_dir(resolved);
    // posix_spawnp em vez de fork+execlp: mesmo motivo do run_cmd (fork a partir
    // da thread de trabalho com a thread de UI viva pode travar no lock do malloc)
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    int devnull = ::open("/dev/null", O_RDWR);
    if (devnull >= 0) {
        posix_spawn_file_actions_adddup2(&fa, devnull, STDIN_FILENO);
        posix_spawn_file_actions_adddup2(&fa, devnull, STDOUT_FILENO);
        posix_spawn_file_actions_adddup2(&fa, devnull, STDERR_FILENO);
        posix_spawn_file_actions_addclose(&fa, devnull);
    }
    char* spawn_argv[] = { const_cast<char*>("xdg-open"), const_cast<char*>(folder.c_str()), nullptr };
    pid_t pid = -1;
    int serr = posix_spawnp(&pid, "xdg-open", &fa, nullptr, spawn_argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    if (serr != 0) {
        if (devnull >= 0) ::close(devnull);
        return err_msg(std::strerror(serr));
    }
    int status = 0;
    waitpid(pid, &status, 0);
    Json out = Json::object();
    out.set("ok", Json::boolean(true));
    out.set("opened", Json::string(folder));
    return out;
}

}  // namespace api