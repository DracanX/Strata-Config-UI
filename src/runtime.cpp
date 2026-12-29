// runtime.cpp — job em segundo plano, servidor do modelo, scanner e logs (porta da parte
// "Job/Serve/scan/log_tail" de server.py).
#include "strata.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace strata {
namespace {

std::string stamp() {
    char buf[32];
    time_t t = ::time(nullptr);
    struct tm tmv;
    ::localtime_r(&t, &tmv);
    ::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &tmv);
    return buf;
}

double now_seconds() {
    using namespace std::chrono;
    return duration_cast<duration<double>>(system_clock::now().time_since_epoch()).count();
}

// verdade como no Python (0, "", null, [] e {} sao falsos)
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

std::string join_argv(const std::vector<std::string>& argv) {
    std::string out;
    for (size_t i = 0; i < argv.size(); ++i) {
        if (i) out += ' ';
        out += argv[i];
    }
    return out;
}

// ultimas `limit` linhas do arquivo (splitlines + [-limit:] do Python)
std::vector<std::string> tail_lines(const std::string& path, size_t limit) {
    std::vector<std::string> lines;
    if (path.empty()) return lines;
    std::ifstream in(path, std::ios::binary);
    if (!in) return lines;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string data = ss.str();
    std::string cur;
    for (char c : data) {
        if (c == '\n') {
            if (!cur.empty() && cur.back() == '\r') cur.pop_back();
            lines.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) lines.push_back(cur);
    if (lines.size() > limit) lines.erase(lines.begin(), lines.begin() + (long)(lines.size() - limit));
    return lines;
}

Json lines_json(const std::vector<std::string>& lines) {
    Json arr = Json::array();
    for (const auto& l : lines) arr.a.push_back(Json::string(l));
    return arr;
}

Json err_json(const std::string& error) {
    Json out = Json::object();
    out.set("ok", Json::boolean(false));
    out.set("error", Json::string(error));
    return out;
}

Json err_json_status(const std::string& error, long long http_status) {
    Json out = err_json(error);
    out.set("http_status", Json::integer(http_status));
    return out;
}

// fork + setsid + execvp com stdout/stderr no arquivo de log e stdin em /dev/null.
// Devolve o pid, ou -1 com `err` preenchido (falha de fork/exec, como o OSError do Python).
pid_t spawn_logged(const std::vector<std::string>& argv, const std::string& log,
                   const std::string& cwd, std::string& err) {
    mkdir_parents(parent_dir(log));
    int fd = ::open(log.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) { err = std::strerror(errno); return -1; }
    std::string header = "$ " + join_argv(argv) + "\n";
    ssize_t ignored = ::write(fd, header.data(), header.size());
    (void)ignored;
    int errpipe[2];
    if (::pipe(errpipe) != 0) { err = std::strerror(errno); ::close(fd); return -1; }
    // CLOEXEC na ponta de escrita: fds sem essa flag SOBREVIVEM ao exec (o contrário
    // do que parece), então o motor de longo prazo seguraria a ponta aberta e o
    // read() abaixo nunca retornaria — serve_start travaria para sempre e a UI
    // ficaria presa em "iniciando…" sem erro. Com CLOEXEC, o exec bem-sucedido
    // fecha a ponta no kernel (read retorna 0) e a falha de exec continua reportando
    // o errno pelo pipe antes do _exit.
    ::fcntl(errpipe[1], F_SETFD, FD_CLOEXEC);
    pid_t pid = ::fork();
    if (pid < 0) {
        err = std::strerror(errno);
        ::close(fd); ::close(errpipe[0]); ::close(errpipe[1]);
        return -1;
    }
    if (pid == 0) {
        ::setsid();
        if (!cwd.empty() && ::chdir(cwd.c_str()) != 0) { /* segue com o cwd atual */ }
        int devnull = ::open("/dev/null", O_RDONLY);
        if (devnull >= 0) { ::dup2(devnull, STDIN_FILENO); ::close(devnull); }
        ::dup2(fd, STDOUT_FILENO);
        ::dup2(fd, STDERR_FILENO);
        if (fd > STDERR_FILENO) ::close(fd);
        ::close(errpipe[0]);
        std::vector<char*> cargv;
        for (const auto& a : argv) cargv.push_back(const_cast<char*>(a.c_str()));
        cargv.push_back(nullptr);
        ::execvp(cargv[0], cargv.data());
        int e = errno;
        ssize_t w = ::write(errpipe[1], &e, sizeof(e));
        (void)w;
        ::_exit(127);
    }
    ::close(fd);
    ::close(errpipe[1]);
    int e = 0;
    ssize_t r = ::read(errpipe[0], &e, sizeof(e));
    ::close(errpipe[0]);
    if (r == (ssize_t)sizeof(e) && e != 0) { err = std::strerror(e); return -1; }
    return pid;
}

// ------------------------------------------------------------------ Job
struct JobState {
    std::mutex lock;
    pid_t pid = 0;
    bool reaped = true;   // true = sem processo (como proc=None no Python)
    int code = 0;
    std::string log;
    std::string label;
};
JobState g_job;

void job_reap() {
    if (g_job.pid > 0 && !g_job.reaped) {
        int status = 0;
        pid_t w = ::waitpid(g_job.pid, &status, WNOHANG);
        if (w == g_job.pid) {
            g_job.reaped = true;
            g_job.code = WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
        }
    }
}

bool job_running() { return g_job.pid > 0 && !g_job.reaped; }

Json job_status_obj() {
    job_reap();
    std::vector<std::string> lines = tail_lines(g_job.log, 120);
    bool running = job_running();
    Json out = Json::object();
    out.set("running", Json::boolean(running));
    out.set("label", Json::string(g_job.label));
    out.set("log", g_job.log.empty() ? Json::null() : Json::string(g_job.log));
    out.set("lines", lines_json(lines));
    bool has_code = g_job.pid > 0 && !running;
    out.set("code", has_code ? Json::integer(g_job.code) : Json::null());
    out.set("ok", has_code ? Json::boolean(g_job.code == 0) : Json::null());
    return out;
}

}  // namespace

Json job_start(const std::vector<std::string>& argv, const std::string& label) {
    std::lock_guard<std::mutex> lock(g_job.lock);
    job_reap();
    if (job_running()) return err_json("ja existe uma tarefa em andamento");
    mkdir_parents(runtime_dir());
    g_job.log = runtime_dir() + "/job-" + stamp() + ".log";
    g_job.label = label;
    std::string err;
    pid_t pid = spawn_logged(argv, g_job.log, "", err);
    if (pid < 0) return err_json(err);
    g_job.pid = pid;
    g_job.reaped = false;
    Json out = Json::object();
    out.set("ok", Json::boolean(true));
    out.set("pid", Json::integer(pid));
    out.set("log", Json::string(g_job.log));
    return out;
}

Json job_status() {
    std::lock_guard<std::mutex> lock(g_job.lock);
    return job_status_obj();
}

// ------------------------------------------------------------------ Serve
std::string serve_state_file() { return runtime_dir() + "/serve.json"; }

struct ServeState {
    std::mutex lock;
    pid_t pid = 0;
    bool adopted = true;  // true = nao e filho desta tela (proc=None no Python)
    bool reaped = true;
    int code = 0;
    std::string model;
    int port = 8080;
    std::string log;
    double started = 0.0;
    std::vector<std::string> argv;
};
ServeState g_serve;

void serve_restore() {
    Json data = read_json(serve_state_file());
    if (!data.is_object() || data.o.empty()) return;
    const Json* pidj = data.find("pid");
    if (pidj && pidj->is_number() && pid_alive(pidj->as_int())) {
        g_serve.pid = (pid_t)pidj->as_int();
        g_serve.adopted = true;
        g_serve.reaped = true;
        const Json* m = data.find("model");
        g_serve.model = (m && py_truthy(*m)) ? m->to_display() : "";
        const Json* p = data.find("port");
        g_serve.port = (p && py_truthy(*p) && p->is_number()) ? (int)p->as_int() : 8080;
        const Json* s = data.find("started");
        g_serve.started = (s && py_truthy(*s) && s->is_number()) ? s->as_double() : 0.0;
        const Json* l = data.find("log");
        g_serve.log = (l && l->is_string()) ? l->as_string() : "";
        g_serve.argv.clear();
        const Json* av = data.find("argv");
        if (av && av->is_array())
            for (const auto& item : av->a) g_serve.argv.push_back(item.to_display());
        return;
    }
    // arquivo orfao: o motor registrado ja saiu
    ::unlink(serve_state_file().c_str());
}

void serve_forget() {
    g_serve.pid = 0;
    g_serve.model = "";
    g_serve.started = 0.0;
    g_serve.adopted = true;
    g_serve.reaped = true;
    ::unlink(serve_state_file().c_str());
}

void serve_reap() {
    if (g_serve.pid > 0 && !g_serve.adopted && !g_serve.reaped) {
        int status = 0;
        pid_t w = ::waitpid(g_serve.pid, &status, WNOHANG);
        if (w == g_serve.pid) {
            g_serve.reaped = true;
            g_serve.code = WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
        }
    }
}

bool serve_settled() {
    serve_reap();
    if (g_serve.pid <= 0) return true;
    // reaped só vale como "terminou" para o processo FILHO (o waitpid coletou
    // o status). Para motor ADOTADO (não-filho, restaurado do serve.json) a
    // flag reaped é sempre true e não diz nada sobre o processo — a verdade é
    // o /proc. Sem esta distinção, serve_stop num motor adotado caía no ramo
    // "nao havia motor carregado por esta tela" e o engine vivo continuava
    // segurando a porta, a placa e a RAM para sempre (e o serve.json sumia).
    if (!g_serve.adopted && g_serve.reaped) return true;
    return !pid_alive((long)g_serve.pid);
}

void signal_group(pid_t pid, int sig) {
    if (::killpg(pid, sig) != 0) ::kill(pid, sig);
}

Json serve_status_obj() {
    serve_reap();
    bool alive = g_serve.pid > 0 && pid_alive((long)g_serve.pid);
    bool has_code = g_serve.pid > 0 && g_serve.reaped;
    int code_val = g_serve.code;
    std::string model = g_serve.model;
    int then_port = g_serve.port;
    if (g_serve.pid > 0 && !alive) {
        // processo morto: sem pid velho e sem serve.json para tras
        g_serve.adopted = true;
        g_serve.reaped = true;
        serve_forget();
    }
    bool ready = alive && serving_ready(then_port);
    std::string state;
    if (alive) state = ready ? "no ar" : "carregando";
    else if (has_code && code_val != 0) state = "parou (codigo " + std::to_string(code_val) + ")";
    else state = "parado";
    Json out = Json::object();
    out.set("ok", Json::boolean(true));
    out.set("running", Json::boolean(alive));
    out.set("ready", Json::boolean(ready));
    out.set("state", Json::string(state));
    out.set("model", Json::string(model));
    out.set("port", Json::integer(then_port));
    out.set("pid", Json::integer(g_serve.pid));
    out.set("code", has_code ? Json::integer(code_val) : Json::null());
    out.set("url", Json::string(ready ? "http://127.0.0.1:" + std::to_string(then_port) + "/" : ""));
    out.set("chat", Json::string("http://127.0.0.1:" + std::to_string(then_port) + "/"));
    out.set("log", g_serve.log.empty() ? Json::null() : Json::string(g_serve.log));
    out.set("lines", lines_json(tail_lines(g_serve.log, 80)));
    out.set("started", Json::real(g_serve.started));
    out.set("command", Json::string(g_serve.argv.empty()
                                        ? "strata serve --profile <run config> --port " + std::to_string(then_port)
                                        : join_argv(g_serve.argv)));
    return out;
}

Json serve_start(const std::string& model_id) {
    std::string exe = strata_exe();
    if (exe.empty()) return err_json("o comando strata nao foi encontrado no PATH");
    std::vector<Json> models = list_models();
    const Json* model = nullptr;
    for (const auto& m : models)
        if (m["id"].to_display() == model_id) { model = &m; break; }
    if (!model)
        return err_json_status("o modelo '" + model_id
                               + "' nao esta na lista agora, entao nao ha o que carregar: "
                                 "adicione-o ou restaure de \"Fora da lista\"", 409);
    std::string config = (*model)["path"].to_display();
    if (!is_file(config))
        return err_json_status("o run config deste modelo nao existe mais: nada foi iniciado", 409);

    std::lock_guard<std::mutex> lock(g_serve.lock);
    serve_reap();
    if (g_serve.pid > 0 && pid_alive((long)g_serve.pid)) {
        if (g_serve.model == model_id) {
            Json out = serve_status_obj();
            out.set("already", Json::boolean(true));
            return out;
        }
        return err_json_status("o motor de '" + g_serve.model
                               + "' esta carregado nesta tela: pare-o antes de carregar "
                                 "outro (uma placa, um modelo por vez)", 409);
    }
    g_serve.pid = 0;
    // porta do run config (int((settings or {}).get("port") or 8080))
    int port = 8080;
    const Json* settings = model->find("settings");
    if (settings && settings->is_object()) {
        const Json* p = settings->find("port");
        if (p && py_truthy(*p)) {
            if (p->is_number()) port = (int)p->as_int();
            else if (p->is_string()) {
                try { port = (int)std::stoll(p->as_string()); } catch (...) { port = 8080; }
            }
        }
    }
    if (port_in_use(port))
        return err_json_status("a porta " + std::to_string(port)
                               + " ja esta ocupada por outro programa. Feche-o, ou troque a "
                                 "\"Porta do motor\" nos ajustes deste modelo, salve e carregue "
                                 "de novo. Nada foi iniciado", 409);

    std::vector<std::string> argv = {exe, "serve", "--profile", config,
                                     "--port", std::to_string(port), "--output", "jsonl"};
    std::string cwd = parent_dir(config);
    Json cfg = read_json(config);
    const Json* known = cfg.find("cwd");
    if (known && py_truthy(*known) && is_dir(known->to_display())) cwd = known->to_display();

    mkdir_parents(runtime_dir());
    g_serve.log = runtime_dir() + "/serve-" + model_id + ".log";
    std::string err;
    pid_t pid = spawn_logged(argv, g_serve.log, cwd, err);
    if (pid < 0) {
        serve_forget();
        return err_json("nao foi possivel iniciar o motor: " + err);
    }
    g_serve.pid = pid;
    g_serve.adopted = false;
    g_serve.reaped = false;
    g_serve.model = model_id;
    g_serve.port = port;
    g_serve.started = now_seconds();
    g_serve.argv = argv;

    Json state = Json::object();
    state.set("pid", Json::integer(pid));
    state.set("model", Json::string(model_id));
    state.set("port", Json::integer(port));
    state.set("log", Json::string(g_serve.log));
    state.set("started", Json::real(g_serve.started));
    Json argv_json = Json::array();
    for (const auto& a : argv) argv_json.a.push_back(Json::string(a));
    state.set("argv", argv_json);
    write_json(serve_state_file(), state);

    Json out = Json::object();
    out.set("ok", Json::boolean(true));
    out.set("pid", Json::integer(pid));
    out.set("model", Json::string(model_id));
    out.set("port", Json::integer(port));
    out.set("log", Json::string(g_serve.log));
    out.set("command", Json::string(join_argv(argv)));
    out.set("note", Json::string("o motor esta carregando: o modelo responde quando a tela "
                                 "disser \"no ar\""));
    return out;
}

Json serve_stop() {
    std::lock_guard<std::mutex> lock(g_serve.lock);
    serve_reap();
    pid_t pid = g_serve.pid;
    if (pid <= 0 || serve_settled()) {
        std::string then = g_serve.model;
        g_serve.adopted = true;
        g_serve.reaped = true;
        serve_forget();
        Json out = Json::object();
        out.set("ok", Json::boolean(true));
        out.set("running", Json::boolean(false));
        out.set("model", Json::string(then));
        out.set("note", Json::string("nao havia motor carregado por esta tela"));
        return out;
    }
    std::string model = g_serve.model;
    std::string sent = "SIGTERM";
    signal_group(pid, SIGTERM);
    // ate ~45 s: o servidor termina os pedidos em andamento e descarrega o modelo antes de sair
    for (int i = 0; i < 90; ++i) {
        if (serve_settled()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    bool forced = false;
    if (!serve_settled()) {
        forced = true;
        sent = "SIGKILL";
        signal_group(pid, SIGKILL);
        for (int i = 0; i < 10; ++i) {
            if (serve_settled()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    }
    bool still = !serve_settled();
    bool has_code = g_serve.reaped;
    int code_val = g_serve.code;
    g_serve.adopted = true;
    g_serve.reaped = true;   // proc=None
    if (!still) serve_forget();
    std::string note;
    if (still) note = "o motor nao terminou: veja o log abaixo";
    else if (forced) note = "motor encerrado (precisou de SIGKILL): a placa e a RAM ficaram livres";
    else note = "motor encerrado: a placa e a RAM ficaram livres";
    Json out = Json::object();
    out.set("ok", Json::boolean(!still));
    out.set("running", Json::boolean(still));
    out.set("model", Json::string(model));
    out.set("signal", Json::string(sent));
    out.set("code", has_code ? Json::integer(code_val) : Json::null());
    out.set("forced", Json::boolean(forced));
    out.set("lines", lines_json(tail_lines(g_serve.log, 20)));
    out.set("note", Json::string(note));
    return out;
}

Json serve_status() {
    std::lock_guard<std::mutex> lock(g_serve.lock);
    return serve_status_obj();
}

void serve_init() { serve_restore(); }

// ------------------------------------------------------------------ scanner e instalacao
Json scan_model_files(const std::string& target) {
    std::string exe = strata_exe();
    if (exe.empty()) return err_json("comando strata nao encontrado");
    std::string expanded = expanduser(trim(target));
    if (!is_file(expanded) && !is_dir(expanded))
        return err_json("nao existe: " + expanded);
    CmdResult res = run_cmd({exe, "scan", expanded, "--output", "json"}, 600);
    return cmd_to_json(humanize(res));
}

Json pick_build(const Json& scan, const std::string& family, const std::string& model) {
    const Json* builds_j = scan.find("builds");
    if (!builds_j || !builds_j->is_array() || builds_j->a.empty()) return Json::null();
    const Json& builds = *builds_j;
    std::string wanted_family = trim(family);
    std::transform(wanted_family.begin(), wanted_family.end(), wanted_family.begin(), ::tolower);
    std::string wanted_model = trim(model);
    std::transform(wanted_model.begin(), wanted_model.end(), wanted_model.begin(), ::tolower);
    auto field_lower = [](const Json& build, const char* key) {
        const Json* v = build.find(key);
        std::string s = (v && py_truthy(*v)) ? v->to_display() : "";
        std::transform(s.begin(), s.end(), s.begin(), ::tolower);
        return s;
    };
    for (const auto& build : builds.a) {
        if (!wanted_family.empty() && field_lower(build, "family") != wanted_family) continue;
        if (!wanted_model.empty() && field_lower(build, "model") != wanted_model) continue;
        const Json* cs = build.find("can_start");
        const Json* st = build.find("state");
        bool can_start = cs && py_truthy(*cs);
        bool complete = st && st->is_string() && st->as_string() == "complete";
        if (can_start || complete) return build;
    }
    for (const auto& build : builds.a) {
        const Json* cs = build.find("can_start");
        if (cs && py_truthy(*cs)) return build;
    }
    return builds.a.empty() ? Json::null() : builds.a.front();
}

std::vector<std::string> add_argv(const std::string& exe, const std::string& source,
                                  const Json& build, const std::string& label,
                                  const Json& context, bool vision, const std::string& folder) {
    std::string family = trim(build["family"].to_display());
    std::string model = trim(build["model"].to_display());
    std::vector<std::string> argv = {exe, "install", "--yes", "--no-start",
                                     "--family", family, "--model", model,
                                     "--gguf-dir", folder.empty() ? source : folder};
    const Json* files = build.find("files");
    if (files && files->is_array()) {
        for (const auto& item : files->a) {
            std::string role = item["role"].to_display();
            std::string path = item["path"].to_display();
            if (!role.empty() && !path.empty()) {
                argv.push_back("--gguf-file");
                argv.push_back(role + "=" + path);
            }
        }
    }
    std::string lab = trim(label);
    if (!lab.empty()) {
        argv.push_back("--custom-label");
        argv.push_back(lab);
    }
    if (py_truthy(context)) {
        argv.push_back("--context");
        argv.push_back(context.to_display());
    }
    if (!vision) {
        argv.push_back("--vision");
        argv.push_back("no");
    }
    argv.push_back("--output");
    argv.push_back("jsonl");
    return argv;
}

// ------------------------------------------------------------------ logs
Json log_tail(int lines) {
    std::vector<std::string> candidates;
    Json state = read_json(state_file());
    for (const char* key : {"loaded", "current"}) {
        const Json* v = state.find(key);
        if (v && v->is_string() && !v->as_string().empty()) candidates.push_back(v->as_string());
    }
    for (const auto& m : list_models()) {
        const Json* log = m["settings"].find("log");
        if (log && log->is_string() && !log->as_string().empty()) candidates.push_back(log->as_string());
    }
    if (is_dir(runtime_dir())) {
        // glob_prefix já devolve caminhos completos; prefixar runtime_dir() de novo
        // gerava paths inexistentes (ordenção e candidatos quebrados)
        std::vector<std::string> found = glob_prefix(runtime_dir(), "engine-");
        std::stable_sort(found.begin(), found.end(), [](const std::string& a, const std::string& b) {
            return file_mtime(a) > file_mtime(b);
        });
        for (const auto& path : found) candidates.push_back(path);
    }
    int n = std::max(1, std::min(lines, 1500));
    for (const auto& path : candidates) {
        if (!is_file(path)) continue;
        std::vector<std::string> all = tail_lines(path, (size_t)n);
        Json out = Json::object();
        out.set("ok", Json::boolean(true));
        out.set("file", Json::string(path));
        out.set("lines", lines_json(all));
        return out;
    }
    Json out = Json::object();
    out.set("ok", Json::boolean(true));
    out.set("file", Json::null());
    out.set("lines", Json::array());
    return out;
}

}  // namespace strata