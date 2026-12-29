// util.cpp — caminhos, arquivos, processos e subprocessos (porta da parte "util" de server.py).
#include "strata.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <memory>
#include <sstream>
#include <chrono>
#include <limits.h>
#include <pwd.h>

#include <dirent.h>
#include <fcntl.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <spawn.h>

extern char **environ;  // usado pelo posix_spawnp

namespace strata {

// --- caminhos ----------------------------------------------------------------
static std::string g_app_dir;
static std::string g_runtime_dir;
static std::string g_home_dir;

const std::string& app_dir() {
    if (g_app_dir.empty()) {
        const char* env = getenv("STRATAUI_APP_DIR");
        if (env && *env) {
            g_app_dir = env;
        } else {
            char buf[4096];
            ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
            if (n > 0) {
                buf[n] = '\0';
                g_app_dir = buf;
                size_t slash = g_app_dir.rfind('/');
                if (slash != std::string::npos) g_app_dir = g_app_dir.substr(0, slash);
                else g_app_dir = ".";
            } else {
                g_app_dir = ".";
            }
        }
        // normaliza: remove "/" final (exceto raiz)
        while (g_app_dir.size() > 1 && g_app_dir.back() == '/') g_app_dir.pop_back();
    }
    return g_app_dir;
}

const std::string& runtime_dir() {
    if (g_runtime_dir.empty()) {
        const char* env = getenv("STRATAUI_RUNTIME_DIR");
        g_runtime_dir = (env && *env) ? env : (app_dir() + "/.runtime");
        while (g_runtime_dir.size() > 1 && g_runtime_dir.back() == '/') g_runtime_dir.pop_back();
    }
    return g_runtime_dir;
}

const std::string& home_dir() {
    if (g_home_dir.empty()) {
        const char* env = getenv("HOME");
        if (env && *env) {
            g_home_dir = env;
            while (g_home_dir.size() > 1 && g_home_dir.back() == '/') g_home_dir.pop_back();
        } else {
            struct passwd* pw = getpwuid(getuid());
            g_home_dir = pw && pw->pw_dir ? pw->pw_dir : "/";
        }
    }
    return g_home_dir;
}

std::string settings_file() { return home_dir() + "/.config/strata/settings.json"; }
std::string state_file() { return home_dir() + "/.strata/data/state.json"; }

std::string expanduser(const std::string& path) {
    if (path == "~") return home_dir();
    if (path.rfind("~/", 0) == 0) return home_dir() + path.substr(1);
    return path;
}

static std::string find_in_path(const std::string& name) {
    const char* pathenv = getenv("PATH");
    if (!pathenv) return "";
    std::string path = pathenv;
    size_t start = 0;
    while (start <= path.size()) {
        size_t sep = path.find(':', start);
        std::string dir = (sep == std::string::npos) ? path.substr(start) : path.substr(start, sep - start);
        if (!dir.empty()) {
            std::string candidate = dir + "/" + name;
            if (access(candidate.c_str(), X_OK) == 0) return candidate;
        }
        if (sep == std::string::npos) break;
        start = sep + 1;
    }
    return "";
}

std::string strata_exe() {
    std::string found = find_in_path("strata");
    if (!found.empty()) return found;
    std::string local = home_dir() + "/.local/bin/strata";
    if (is_file(local)) return local;
    return "";
}

// --- json em disco -----------------------------------------------------------
Json read_json(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return Json::null();
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    if (!text.empty() && (unsigned char)text[0] == 0xEF && text.size() >= 3
        && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF)
        text.erase(0, 3);   // BOM utf-8-sig
    if (text.empty()) return Json::null();
    try {
        return parse(text);
    } catch (...) {
        return Json::null();
    }
}

Json read_json_or(const std::string& path, Json fallback) {
    Json j = read_json(path);
    return j.is_null() ? std::move(fallback) : j;
}

bool write_json(const std::string& path, const Json& data) {
    mkdir_parents(parent_dir(path));
    std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << dump(data, 2) << "\n";
        out.flush();
        if (!out) return false;
    }
    // se o rename falhar, o arquivo antigo fica intacto e o .tmp não sobra para trás
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        ::unlink(tmp.c_str());
        return false;
    }
    return true;
}

std::string backup(const std::string& path) {
    if (!is_file(path)) return "";
    char stamp[32];
    std::time_t now = std::time(nullptr);
    struct std::tm tm_buf;
    localtime_r(&now, &tm_buf);
    std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm_buf);
    std::string dir = parent_dir(path);
    std::string name = file_name(path);
    std::string target = dir + "/" + name + ".bak-" + stamp;
    int n = 1;
    while (is_file(target)) {
        target = dir + "/" + name + ".bak-" + stamp + "-" + std::to_string(n);
        ++n;
    }
    // copia o arquivo
    std::ifstream in(path, std::ios::binary);
    std::ofstream out(target, std::ios::binary | std::ios::trunc);
    if (!in || !out) return "";
    out << in.rdbuf();
    return target;
}

// --- arquivos ----------------------------------------------------------------
bool is_file(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return false;
    return S_ISREG(st.st_mode);
}

bool is_dir(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return false;
    return S_ISDIR(st.st_mode);
}

std::string parent_dir(const std::string& path) {
    size_t slash = path.rfind('/');
    if (slash == std::string::npos) return ".";
    if (slash == 0) return "/";
    return path.substr(0, slash);
}

std::string file_name(const std::string& path) {
    size_t slash = path.rfind('/');
    return (slash == std::string::npos) ? path : path.substr(slash + 1);
}

std::string resolve_path(const std::string& path) {
    char buf[PATH_MAX];
    if (realpath(path.c_str(), buf)) return buf;
    return path;
}

long long file_size(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return -1;
    return (long long)st.st_size;
}

double file_mtime(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return 0.0;
    return (double)st.st_mtime;
}

std::vector<std::string> list_dir_sorted(const std::string& dir) {
    std::vector<std::string> out;
    DIR* d = opendir(dir.c_str());
    if (!d) return out;
    struct dirent* ent;
    while ((ent = readdir(d)) != nullptr) {
        std::string name = ent->d_name;
        if (name == "." || name == "..") continue;
        out.push_back(name);
    }
    closedir(d);
    std::sort(out.begin(), out.end());
    return out;
}

static bool ends_with(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}
static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

std::vector<std::string> glob_json(const std::string& dir) {
    std::vector<std::string> out;
    for (const auto& name : list_dir_sorted(dir))
        if (ends_with(name, ".json")) out.push_back(dir + "/" + name);
    return out;
}

std::vector<std::string> glob_prefix(const std::string& dir, const std::string& prefix) {
    std::vector<std::string> out;
    for (const auto& name : list_dir_sorted(dir))
        if (starts_with(name, prefix) && ends_with(name, ".json")) out.push_back(dir + "/" + name);
    return out;
}

void mkdir_parents(const std::string& dir) {
    if (dir.empty()) return;
    std::string acc;
    size_t i = 0;
    if (dir[0] == '/') { acc = "/"; i = 1; }
    while (i <= dir.size()) {
        size_t sep = dir.find('/', i);
        std::string part = (sep == std::string::npos) ? dir.substr(i) : dir.substr(i, sep - i);
        if (!part.empty()) {
            if (!acc.empty() && acc.back() != '/') acc += "/";
            acc += part;
            mkdir(acc.c_str(), 0777);
        }
        if (sep == std::string::npos) break;
        i = sep + 1;
    }
}

long long walk_bytes(const std::string& dir) {
    long long total = 0;
    std::vector<std::string> stack{dir};
    while (!stack.empty()) {
        std::string current = stack.back();
        stack.pop_back();
        DIR* d = opendir(current.c_str());
        if (!d) continue;
        struct dirent* ent;
        while ((ent = readdir(d)) != nullptr) {
            std::string name = ent->d_name;
            if (name == "." || name == "..") continue;
            std::string full = current + "/" + name;
            struct stat st;
            if (lstat(full.c_str(), &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) stack.push_back(full);
            else if (S_ISREG(st.st_mode)) total += st.st_size;
        }
        closedir(d);
    }
    return total;
}

void remove_tree(const std::string& dir) {
    std::vector<std::string> stack{dir};
    while (!stack.empty()) {
        std::string current = stack.back();
        stack.pop_back();
        DIR* d = opendir(current.c_str());
        if (d) {
            struct dirent* ent;
            while ((ent = readdir(d)) != nullptr) {
                std::string name = ent->d_name;
                if (name == "." || name == "..") continue;
                std::string full = current + "/" + name;
                struct stat st;
                if (lstat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) stack.push_back(full);
                else unlink(full.c_str());
            }
            closedir(d);
        }
        rmdir(current.c_str());
    }
}

std::string random_hex4() {
    unsigned char bytes[4];
    int fd = open("/dev/urandom", O_RDONLY);
    std::string out;
    if (fd >= 0) {
        ssize_t n = read(fd, bytes, 4);
        close(fd);
        if (n == 4) {
            char buf[16];
            for (int i = 0; i < 4; ++i) std::snprintf(buf + i * 2, 3, "%02x", bytes[i]);
            buf[8] = '\0';
            return buf;
        }
    }
    unsigned seed = (unsigned)(getpid() * 2654435761u + time(nullptr));
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%08x", seed);
    return buf;
}

// --- processos ---------------------------------------------------------------
bool pid_alive(long pid) {
    if (pid <= 0) return false;
    std::string stat_path = "/proc/" + std::to_string(pid) + "/stat";
    std::ifstream in(stat_path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string stat = ss.str();
    size_t close = stat.rfind(')');
    if (close == std::string::npos || close + 2 >= stat.size()) return false;
    char state = stat[close + 2];
    return state != 'Z' && state != 'X' && state != 'x';
}

bool port_in_use(int port, const std::string& host) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return false;
    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 400000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    struct sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = inet_addr(host.c_str());
    bool in_use = connect(sock, (struct sockaddr*)&addr, sizeof(addr)) == 0;
    close(sock);
    return in_use;
}

bool serving_ready(int port) {
    // GET http://127.0.0.1:<porta>/v1/models — 2xx conta como pronto
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return false;
    struct timeval tv;
    tv.tv_sec = 1;
    tv.tv_usec = 500000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    struct sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (connect(sock, (struct sockaddr*)&addr, sizeof(addr)) != 0) { close(sock); return false; }
    std::string req = "GET /v1/models HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    ssize_t sent = send(sock, req.c_str(), req.size(), MSG_NOSIGNAL);
    bool ready = false;
    if (sent > 0) {
        char buf[256];
        ssize_t n = recv(sock, buf, sizeof(buf) - 1, 0);
        if (n > 0) {
            buf[n] = '\0';
            // "HTTP/1.x 2NN"
            if (starts_with(buf, "HTTP/") && n >= 12) {
                int code = atoi(buf + 9);
                ready = code >= 200 && code < 300;
            }
        }
    }
    close(sock);
    return ready;
}

std::string size_text(double n) {
    char buf[64];
    if (n >= 1073741824 * 0.1) std::snprintf(buf, sizeof(buf), "%.1f GB", n / 1073741824.0);
    else std::snprintf(buf, sizeof(buf), "%.0f MB", n / 1048576.0);
    return buf;
}

// --- validacoes de id/nome (equivalentes aos regex de server.py) -------------
bool model_id_ok(const std::string& s) {
    if (s.empty() || s.size() > 120) return false;
    for (char c : s)
        if (!(isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-')) return false;
    return true;
}

bool engine_folder_ok(const std::string& s) {
    // [0-9][A-Za-z0-9._+-]{2,120}
    if (s.size() < 3 || s.size() > 121) return false;
    if (s[0] < '0' || s[0] > '9') return false;
    for (size_t i = 1; i < s.size(); ++i) {
        char c = s[i];
        if (!(isalnum((unsigned char)c) || c == '.' || c == '_' || c == '+' || c == '-')) return false;
    }
    return true;
}

bool engine_family_ok(const std::string& s) {
    if (s == "qwen") return true;
    if (starts_with(s, "shape:")) {
        std::string shape = s.substr(6);
        if (shape.empty() || shape.size() > 40) return false;
        for (char c : shape)
            if (!(isalnum((unsigned char)c) || c == '_')) return false;
        return true;
    }
    return false;
}

bool typed_ok(const std::string& got, const std::vector<std::string>& names) {
    std::string lower = got;
    for (auto& c : lower) c = (char)tolower((unsigned char)c);
    // strip
    size_t b = lower.find_first_not_of(" \t\r\n");
    size_t e = lower.find_last_not_of(" \t\r\n");
    lower = (b == std::string::npos) ? "" : lower.substr(b, e - b + 1);
    if (lower.empty()) return false;
    for (const auto& name : names) {
        if (name.empty()) continue;
        std::string n = name;
        for (auto& c : n) c = (char)tolower((unsigned char)c);
        size_t nb = n.find_first_not_of(" \t\r\n");
        size_t ne = n.find_last_not_of(" \t\r\n");
        n = (nb == std::string::npos) ? "" : n.substr(nb, ne - nb + 1);
        if (n == lower) return true;
    }
    return false;
}

// --- subprocessos ------------------------------------------------------------
CmdResult run_cmd(const std::vector<std::string>& argv, int timeout_sec) {
    CmdResult result;
    result.ok = false;
    result.code = -1;
    result.has_json = false;
    if (argv.empty()) {
        result.error = "argv vazio";
        return result;
    }
    int out_pipe[2], err_pipe[2];
    if (pipe(out_pipe) != 0 || pipe(err_pipe) != 0) {
        result.error = std::strerror(errno);
        return result;
    }
    // posix_spawnp em vez de fork+execvp: num programa multithread o filho do
    // fork pode herdar o lock do malloc da thread de UI e travar antes do exec
    std::vector<char*> cargv;
    for (const auto& a : argv) cargv.push_back(const_cast<char*>(a.c_str()));
    cargv.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, out_pipe[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&fa, err_pipe[1], STDERR_FILENO);
    posix_spawn_file_actions_addopen(&fa, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addclose(&fa, out_pipe[0]);
    posix_spawn_file_actions_addclose(&fa, out_pipe[1]);
    posix_spawn_file_actions_addclose(&fa, err_pipe[0]);
    posix_spawn_file_actions_addclose(&fa, err_pipe[1]);
    pid_t pid = -1;
    int serr = posix_spawnp(&pid, cargv[0], &fa, nullptr, cargv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    close(out_pipe[1]);
    close(err_pipe[1]);
    if (serr != 0) {
        close(out_pipe[0]); close(err_pipe[0]);
        result.error = std::strerror(serr);
        return result;
    }
    fcntl(out_pipe[0], F_SETFL, O_NONBLOCK);
    fcntl(err_pipe[0], F_SETFL, O_NONBLOCK);

    std::string stdout_text, stderr_text;
    char buf[8192];
    bool out_done = false, err_done = false;
    auto start = std::chrono::steady_clock::now();
    int status = 0;
    bool exited = false;
    while (!out_done || !err_done) {
        if (!exited) {
            int w = waitpid(pid, &status, WNOHANG);
            if (w == pid) {
                exited = true;
                // drena os pipes: o primeiro read pós-saída pode trazer dados,
                // então coleta antes de marcar concluído (EAGAIN/EOF encerram)
                ssize_t n = read(out_pipe[0], buf, sizeof(buf));
                if (n > 0) stdout_text.append(buf, n);
                else out_done = true;
                n = read(err_pipe[0], buf, sizeof(buf));
                if (n > 0) stderr_text.append(buf, n);
                else err_done = true;
            }
        }
        struct pollfd pfds[2];
        int nfds = 0;
        if (!out_done) { pfds[nfds].fd = out_pipe[0]; pfds[nfds].events = POLLIN; nfds++; }
        if (!err_done) { pfds[nfds].fd = err_pipe[0]; pfds[nfds].events = POLLIN; nfds++; }
        auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - start).count();
        if (nfds == 0) break;
        int pr = poll(pfds, nfds, exited ? 100 : 200);
        if (pr < 0) break;
        for (int i = 0; i < nfds; ++i) {
            if (pfds[i].revents & (POLLIN | POLLERR | POLLHUP)) {
                ssize_t n = read(pfds[i].fd, buf, sizeof(buf));
                if (n > 0) {
                    if (pfds[i].fd == out_pipe[0]) stdout_text.append(buf, n);
                    else stderr_text.append(buf, n);
                } else if (n == 0) {
                    if (pfds[i].fd == out_pipe[0]) out_done = true;
                    else err_done = true;
                }
            }
        }
        if (!exited && elapsed >= timeout_sec) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            close(out_pipe[0]); close(err_pipe[0]);
            result.ok = false;
            result.code = -1;
            result.error = "tempo esgotado (" + std::to_string(timeout_sec) + "s)";
            return result;
        }
    }
    close(out_pipe[0]);
    close(err_pipe[0]);
    if (!exited) {
        waitpid(pid, &status, 0);
        exited = true;
    }
    result.code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    result.ok = (result.code == 0);
    result.text = stdout_text + stderr_text;
    // espaco no fim (rstrip do Python)
    size_t endp = result.text.find_last_not_of(" \t\r\n");
    result.text = (endp == std::string::npos) ? "" : result.text.substr(0, endp + 1);
    if (result.text.size() > 6000) result.text = result.text.substr(result.text.size() - 6000);
    try {
        result.json = parse(stdout_text);
        result.has_json = true;
    } catch (...) {
        result.has_json = false;
    }
    return result;
}

Json cmd_to_json(const CmdResult& res) {
    Json out = Json::object();
    out.set("ok", Json::boolean(res.ok));
    if (res.code >= 0) out.set("code", Json::integer(res.code));
    if (!res.text.empty()) out.set("text", Json::string(res.text));
    if (res.has_json) out.set("json", res.json);
    if (!res.error.empty()) out.set("error", Json::string(res.error));
    return out;
}

CmdResult humanize(const CmdResult& res) {
    CmdResult out = res;
    if (out.ok) return out;
    std::string message;
    if (out.has_json && out.json.is_object()) {
        const Json* inner = out.json.find("error");
        if (inner && inner->is_object()) {
            const Json* msg = inner->find("message");
            if (msg && msg->is_string()) message = msg->as_string();
        } else if (inner && inner->is_string()) {
            message = inner->as_string();
        }
    }
    if (message.empty()) {
        std::istringstream lines(out.text);
        std::string line;
        while (std::getline(lines, line)) {
            size_t pos = line.find("error:");
            if (pos != std::string::npos) {
                message = line.substr(pos + 6);
                size_t b = message.find_first_not_of(" \t");
                size_t e = message.find_last_not_of(" \t\r");
                message = (b == std::string::npos) ? "" : message.substr(b, e - b + 1);
                break;
            }
        }
    }
    if (message.empty()) {
        std::istringstream lines(out.text);
        std::string line;
        while (std::getline(lines, line)) {
            size_t b = line.find_first_not_of(" \t\r");
            size_t e = line.find_last_not_of(" \t\r");
            if (b != std::string::npos) message = line.substr(b, e - b + 1);
        }
    }
    if (message.empty()) {
        message = "strata terminou com codigo " + std::to_string(res.code);
    }
    out.error = message;
    return out;
}

}  // namespace strata