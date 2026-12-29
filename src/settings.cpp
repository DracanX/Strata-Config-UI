// settings.cpp — gravacao de ajustes no run config, previa do comando e perfis.
#include "strata.hpp"
#include "catalog.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <optional>
#include <unistd.h>

namespace strata {

// --- helpers (mesma semantica dos de server.py) ------------------------------
static const std::vector<std::string> CONTEXT_FLAGS = {"--max-context", "--ctx", "--context"};
static const std::vector<std::string> KV_WORDS = {"auto", "int8", "fp16", "k8v4", "q4_0", "fp8"};

static bool has_arg(const std::vector<std::string>& args, const std::string& flag) {
    for (const auto& a : args) if (a == flag) return true;
    return false;
}

static std::vector<std::string> set_arg(const std::vector<std::string>& args,
                                        const std::vector<std::string>& flags,
                                        const std::string& value) {
    bool value_ok = !value.empty();
    std::vector<std::string> out;
    bool placed = false, skip = false;
    for (size_t i = 0; i < args.size(); ++i) {
        if (skip) { skip = false; continue; }
        bool is_flag = false;
        for (const auto& f : flags) if (f == args[i]) { is_flag = true; break; }
        if (is_flag) {
            if (!placed && value_ok) { out.push_back(args[i]); out.push_back(value); placed = true; }
            if (i + 1 < args.size() && args[i + 1].rfind("--", 0) != 0) skip = true;
            continue;
        }
        out.push_back(args[i]);
    }
    if (!placed && value_ok) { out.push_back(flags[0]); out.push_back(value); }
    return out;
}

static std::vector<std::string> drop_arg(const std::vector<std::string>& args,
                                         const std::string& flag) {
    std::vector<std::string> out;
    bool skip = false;
    for (size_t i = 0; i < args.size(); ++i) {
        if (skip) { skip = false; continue; }
        if (args[i] == flag) {
            if (i + 1 < args.size() && args[i + 1].rfind("--", 0) != 0) skip = true;
            continue;
        }
        out.push_back(args[i]);
    }
    return out;
}

static std::vector<std::string> drop_mtp_mode_word(const std::vector<std::string>& args) {
    std::vector<std::string> out;
    for (size_t i = 0; i < args.size();) {
        if (args[i] == "--mtp" && i + 1 < args.size()) {
            std::string next = args[i + 1];
            for (auto& c : next) c = (char)tolower((unsigned char)c);
            size_t b = next.find_first_not_of(" \t\r\n");
            size_t e = next.find_last_not_of(" \t\r\n");
            next = (b == std::string::npos) ? "" : next.substr(b, e - b + 1);
            if (next == "on" || next == "off" || next == "auto") { i += 2; continue; }
        }
        out.push_back(args[i]);
        ++i;
    }
    return out;
}

static std::string strip(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    size_t e = s.find_last_not_of(" \t\r\n");
    return (b == std::string::npos) ? "" : s.substr(b, e - b + 1);
}

static std::string lower_strip(const std::string& s) {
    std::string out = s;
    for (auto& c : out) c = (char)tolower((unsigned char)c);
    return strip(out);
}

// str(x) do Python para valores de patch (None -> "")
static std::string py_str(const Json& v) {
    if (v.is_null()) return "";
    if (v.is_bool()) return v.as_bool() ? "True" : "False";
    if (v.is_int()) return std::to_string(v.as_int());
    if (v.is_double()) return Json::format_double(v.as_double());
    if (v.is_string()) return v.as_string();
    return dump(v);
}

// verdade do Python: None/false/0/"" = false
static bool py_truthy(const Json& v) {
    if (v.is_null()) return false;
    if (v.is_bool()) return v.as_bool();
    if (v.is_int()) return v.as_int() != 0;
    if (v.is_double()) return v.as_double() != 0.0;
    if (v.is_string()) return !v.as_string().empty();
    return true;
}

// int(float(value)) do Python; nullopt quando falha
static std::optional<long long> num_of(const Json& v) {
    if (v.is_null()) return std::nullopt;
    if (v.is_int()) return v.as_int();
    if (v.is_double()) return (long long)v.as_double();
    if (v.is_bool()) return v.as_bool() ? 1 : 0;
    if (v.is_string()) {
        std::string text = strip(v.as_string());
        if (text.empty()) return std::nullopt;
        errno = 0;
        char* endp = nullptr;
        double value = std::strtod(text.c_str(), &endp);
        if (errno != 0 || !endp || *endp != '\0') return std::nullopt;
        return (long long)value;
    }
    return std::nullopt;
}

static Json args_to_json(const std::vector<std::string>& args) {
    Json out = Json::array();
    for (const auto& a : args) out.a.push_back(Json::string(a));
    return out;
}

Json save_settings(const std::string& model_id, const Json& patch, bool dry_run) {
    std::string path = model_path(model_id);
    Json out = Json::object();
    if (path.empty()) {
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string("modelo nao encontrado"));
        return out;
    }
    Json cfg = read_json(path);
    if (!cfg.is_object()) {
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string("run config ilegivel"));
        return out;
    }
    std::vector<std::string> args;
    const Json* a = cfg.find("args");
    if (a && a->is_array()) for (const auto& item : a->a) args.push_back(item.to_display());

    // context
    std::optional<long long> context;
    if (patch.has("context")) context = num_of(patch["context"]);
    if (context) {
        if (*context != 0) {
            long long clamped = std::max(2048LL, std::min((long long)*context, 1LL << 21));
            args = set_arg(args, CONTEXT_FLAGS, std::to_string(clamped));
        } else {
            args = set_arg(args, CONTEXT_FLAGS, "");   // limpa a flag antiga, como nos demais num keys
        }
    }
    // kv
    if (patch.has("kv")) {
        std::string kv = lower_strip(py_str(patch["kv"]));
        if (!kv.empty()) {
            bool ok = false;
            for (const auto& w : KV_WORDS) if (w == kv) { ok = true; break; }
            if (!ok) {
                std::string joined;
                for (const auto& w : KV_WORDS) {
                    if (w == "fp8") continue;
                    if (!joined.empty()) joined += ", ";
                    joined += w;
                }
                std::string msg = "cache KV: " + py_repr(kv)
                    + " nao e um formato do motor \u2014 use " + joined
                    + " (int8 e o Q8_0 do GGML; fp8 so em placas CUDA)";
                Json errs = Json::array();
                errs.a.push_back(Json::string(msg));
                out.set("ok", Json::boolean(false));
                out.set("error", Json::string(msg));
                out.set("errors", std::move(errs));
                return out;
            }
            args = (kv == "auto") ? set_arg(args, {"--kv"}, "")
                                  : set_arg(args, {"--kv"}, kv);
        }
    }
    // chaves numericas simples
    struct NumKey { const char* key; std::vector<std::string> flags; };
    const NumKey num_keys[] = {
        {"kv_resident", {"--kv-resident"}}, {"prefill", {"--prefill"}},
        {"parallel", {"--parallel"}}, {"vram_reserve", {"--vram-reserve-mib"}},
        {"spec", {"--spec"}},
    };
    for (const auto& nk : num_keys) {
        if (!patch.has(nk.key)) continue;
        std::optional<long long> value = num_of(patch[nk.key]);
        long long v = value.value_or(0);
        if (std::string(nk.key) == "spec" && v != 0)
            v = std::max(1LL, std::min(v, 16LL));      // --spec N do motor (1..16)
        args = set_arg(args, nk.flags, v != 0 ? std::to_string(v) : "");
    }
    // vision
    if (patch.has("vision")) {
        bool on = py_truthy(patch["vision"]);
        if (on && !has_arg(args, "--vision")) args.push_back("--vision");
        else if (!on) args = drop_arg(args, "--vision");
    }
    // port
    if (patch.has("port")) {
        std::optional<long long> port = num_of(patch["port"]);
        if (port && *port >= 1024 && *port <= 65535) {
            cfg.set("port", Json::integer(*port));
        } else {
            std::string msg = "porta: use um numero inteiro entre 1024 e 65535";
            Json errs = Json::array();
            errs.a.push_back(Json::string(msg));
            out.set("ok", Json::boolean(false));
            out.set("error", Json::string(msg));
            out.set("errors", std::move(errs));
            return out;
        }
    }
    // mtp (o modo mora SO em qwen4_mtp_mode)
    if (patch.has("mtp")) {
        std::string mtp = lower_strip(py_str(patch["mtp"]));
        if (mtp == "on" || mtp == "off" || mtp == "auto") {
            cfg.set("qwen4_mtp_mode", Json::string(mtp));
            args = drop_mtp_mode_word(args);
            if (mtp == "off") {
                cfg.set("mtp", Json::boolean(false));      // a chave que o Strata respeita
                args = drop_arg(args, "--spec-min-p");
                args = drop_arg(args, "--batch-mtp");
            } else {
                cfg.remove("mtp");                          // ausente = o Strata decide
            }
        }
    }
    // mtp_spec
    if (patch.has("mtp_spec")) {
        std::string raw = strip(py_str(patch["mtp_spec"]));
        if (raw.empty() || raw == "0") {
            cfg.remove("qwen4_mtp_spec");                   // vazio = volta ao padrao (3)
        } else {
            std::optional<long long> value = num_of(patch["mtp_spec"]);
            if (!value) {
                std::string msg = "tokens por aposta: use um numero inteiro de 1 a 8";
                Json errs = Json::array();
                errs.a.push_back(Json::string(msg));
                out.set("ok", Json::boolean(false));
                out.set("error", Json::string(msg));
                out.set("errors", std::move(errs));
                return out;
            }
            cfg.set("qwen4_mtp_spec", Json::integer(std::max(1LL, std::min(*value, 8LL))));
        }
    }
    // chaves de texto simples
    for (const char* key : {"drafting", "thinking", "effort"}) {
        if (patch.has(key)) {
            std::string value = strip(py_str(patch[key]));
            if (!value.empty()) cfg.set(key, Json::string(value));
        }
    }

    cfg.set("args", args_to_json(args));
    // opcoes do catalogo (extra)
    if (patch.has("extra")) {
        const Json* extra = patch.find("extra");
        if (extra && extra->is_object() && !extra->o.empty()) {
            auto [new_args, errors] = catalog::apply_patch(cfg, *extra);
            if (!errors.empty()) {
                std::string joined;
                for (const auto& e : errors) {
                    if (!joined.empty()) joined += "; ";
                    joined += e;
                }
                Json errs = Json::array();
                for (const auto& e : errors) errs.a.push_back(Json::string(e));
                out.set("ok", Json::boolean(false));
                out.set("error", Json::string(joined));
                out.set("errors", std::move(errs));
                return out;
            }
            args = new_args;
            cfg.set("args", args_to_json(args));
        }
    }
    cfg.set("args_written", args_to_json(args));

    long long port = cfg["port"].is_int() ? cfg["port"].as_int() : 0;
    if (port == 0) port = 8080;
    const Json* mtp_mode = cfg.find("qwen4_mtp_mode");
    const Json* cwd = cfg.find("cwd");

    if (dry_run) {
        out.set("ok", Json::boolean(true));
        out.set("dry_run", Json::boolean(true));
        out.set("path", Json::string(path));
        out.set("args", args_to_json(args));
        out.set("port", Json::integer(port));
        out.set("mtp_mode", mtp_mode ? *mtp_mode : Json::null());
        out.set("cwd", Json::string((cwd && !cwd->is_null()) ? cwd->to_display() : ""));
        return out;
    }
    std::string saved = backup(path);
    if (!write_json(path, cfg)) {
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string("falha ao gravar o run config"));
        return out;
    }
    out.set("ok", Json::boolean(true));
    out.set("backup", saved.empty() ? Json::null() : Json::string(saved));
    out.set("path", Json::string(path));
    out.set("args", args_to_json(args));
    out.set("mtp_mode", mtp_mode ? *mtp_mode : Json::null());
    return out;
}

Json preview_settings(const std::string& model_id, const Json& patch) {
    std::string path = model_path(model_id);
    Json out = Json::object();
    if (path.empty()) {
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string("modelo nao encontrado"));
        return out;
    }
    Json res = save_settings(model_id, patch, true);
    if (!res["ok"].as_bool()) return res;
    std::string exe = strata_exe();
    if (exe.empty()) exe = "strata";
    long long port = res["port"].is_int() ? res["port"].as_int() : 8080;
    std::vector<std::string> argv = {exe, "serve", "--profile", path,
                                     "--port", std::to_string(port), "--output", "jsonl"};
    std::string command;
    for (const auto& item : argv) {
        if (!command.empty()) command += " ";
        command += item;
    }
    std::vector<std::string> args;
    if (res["args"].is_array())
        for (const auto& item : res["args"].a) args.push_back(item.to_display());
    std::string args_line;
    for (const auto& item : args) {
        if (!args_line.empty()) args_line += " ";
        args_line += item;
    }
    Json argv_json = Json::array();
    for (const auto& item : argv) argv_json.a.push_back(Json::string(item));
    Json args_json = Json::array();
    for (const auto& item : args) args_json.a.push_back(Json::string(item));
    std::string cwd = res["cwd"].is_string() && !res["cwd"].as_string().empty()
                        ? res["cwd"].as_string() : parent_dir(path);
    out.set("ok", Json::boolean(true));
    out.set("argv", std::move(argv_json));
    out.set("command", Json::string(command));
    out.set("args", std::move(args_json));
    out.set("args_line", Json::string(args_line));
    out.set("port", Json::integer(port));
    out.set("config", Json::string(path));
    out.set("cwd", Json::string(cwd));
    out.set("dry_run", Json::boolean(true));
    out.set("note", Json::string(
        "nada foi gravado: a previa usa a mesma conta do botao Gravar, com os valores que estao na "
        "tela agora."));
    return out;
}

// --- perfis desta tela -------------------------------------------------------
static std::string profiles_dir() { return runtime_dir() + "/profiles"; }

static bool profile_path(const std::string& name, std::string& out) {
    std::string clean;
    for (char c : name) {
        if (isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-') clean += c;
        else if (clean.empty() || clean.back() != '-') clean += '-';
    }
    // strip("-._")
    size_t b = clean.find_first_not_of("-._");
    if (b != std::string::npos) clean = clean.substr(b);
    size_t e = clean.find_last_not_of("-._");
    if (e != std::string::npos) clean = clean.substr(0, e + 1);
    if (clean.size() > 48) clean = clean.substr(0, 48);
    if (clean.empty()) return false;
    out = profiles_dir() + "/" + clean + ".json";
    return true;
}

std::vector<Json> list_profiles() {
    std::vector<Json> out;
    for (const auto& file : glob_json(profiles_dir())) {
        std::string name = file_name(file);
        name.erase(name.size() - 5);
        Json data = read_json_or(file, Json::object());
        std::string saved_at = data["saved_at"].is_string() ? data["saved_at"].as_string() : "";
        std::string model = data["model"].is_string() ? data["model"].as_string() : "";
        int keys = 0;
        const Json* settings = data.find("settings");
        if (settings && settings->is_object()) {
            for (const auto& kv : settings->o) {
                // v not in (None, "", False) — em Python 0 == False, entao 0 tambem fora
                const Json& v = kv.second;
                if (v.is_null()) continue;
                if (v.is_string() && v.as_string().empty()) continue;
                if (v.is_bool() && !v.as_bool()) continue;
                if (v.is_int() && v.as_int() == 0) continue;
                if (v.is_double() && v.as_double() == 0.0) continue;
                ++keys;
            }
        }
        Json row = Json::object();
        row.set("name", Json::string(name));
        row.set("saved_at", Json::string(saved_at));
        row.set("model", Json::string(model));
        row.set("keys", Json::integer(keys));
        out.push_back(std::move(row));
    }
    return out;
}

Json save_profile(const std::string& name, const Json& settings, const std::string& model_id) {
    std::string file;
    Json out = Json::object();
    if (!profile_path(name, file)) {
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string("de um nome ao perfil (letras, numeros, ponto, hifen)"));
        return out;
    }
    if (!settings.is_object() || settings.o.empty()) {
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string("nao ha valores para salvar neste formulario"));
        return out;
    }
    std::string stem = file_name(file);
    stem.erase(stem.size() - 5);
    mkdir_parents(profiles_dir());
    char stamp[32];
    std::time_t now = std::time(nullptr);
    struct std::tm tm_buf;
    localtime_r(&now, &tm_buf);
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tm_buf);
    Json data = Json::object();
    data.set("name", Json::string(stem));
    data.set("model", Json::string(model_id));
    data.set("saved_at", Json::string(stamp));
    data.set("settings", settings);
    if (!write_json(file, data)) {
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string("falha ao gravar o perfil"));
        return out;
    }
    out.set("ok", Json::boolean(true));
    out.set("name", Json::string(stem));
    out.set("path", Json::string(file));
    return out;
}

Json load_profile(const std::string& name) {
    std::string file;
    Json out = Json::object();
    if (!profile_path(name, file) || !is_file(file)) {
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string("perfil nao encontrado"));
        return out;
    }
    std::string stem = file_name(file);
    stem.erase(stem.size() - 5);
    Json data = read_json_or(file, Json::object());
    const Json* settings = data.find("settings");
    out.set("ok", Json::boolean(true));
    out.set("name", Json::string(stem));
    out.set("settings", (settings && !settings->is_null()) ? *settings : Json::object());
    out.set("model", Json::string(data["model"].is_string() ? data["model"].as_string() : ""));
    out.set("saved_at", Json::string(data["saved_at"].is_string() ? data["saved_at"].as_string() : ""));
    return out;
}

Json delete_profile(const std::string& name) {
    std::string file;
    Json out = Json::object();
    if (!profile_path(name, file) || !is_file(file)) {
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string("perfil nao encontrado"));
        return out;
    }
    std::string stem = file_name(file);
    stem.erase(stem.size() - 5);
    if (unlink(file.c_str()) != 0) {
        out.set("ok", Json::boolean(false));
        out.set("error", Json::string(std::string("nao foi possivel apagar o perfil: ") + std::strerror(errno)));
        return out;
    }
    out.set("ok", Json::boolean(true));
    out.set("name", Json::string(stem));
    return out;
}

}  // namespace strata