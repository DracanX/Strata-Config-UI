// strata.hpp — logica de dominio do StrataUI (porta de server.py, sem o HTTP).
#pragma once

#include <string>
#include <vector>
#include "json.hpp"

using namespace sjson;

namespace strata {

// --- caminhos e ambiente ----------------------------------------------------
const std::string& app_dir();        // pasta do binario (fallback da pasta .runtime)
const std::string& runtime_dir();    // STRATAUI_RUNTIME_DIR ou <app>/.runtime
const std::string& home_dir();
std::string settings_file();         // ~/.config/strata/settings.json
std::string state_file();            // ~/.strata/data/state.json
std::string strata_exe();            // caminho do executavel strata ("" = ausente)
std::string expanduser(const std::string& path);

// --- json em disco ----------------------------------------------------------
Json read_json(const std::string& path);                  // null se falhar
Json read_json_or(const std::string& path, Json fallback);
bool write_json(const std::string& path, const Json& data);      // atomico (.tmp + rename); false se falhou
std::string backup(const std::string& path);              // copia .bak-AAAAMMDD-HHMMSS; "" = nada

// --- arquivos e processos ---------------------------------------------------
bool is_file(const std::string& path);
bool is_dir(const std::string& path);
std::string parent_dir(const std::string& path);
std::string file_name(const std::string& path);
std::string resolve_path(const std::string& path);
long long file_size(const std::string& path);
double file_mtime(const std::string& path);
std::vector<std::string> list_dir_sorted(const std::string& dir);          // nomes
std::vector<std::string> glob_json(const std::string& dir);                // *.json
std::vector<std::string> glob_prefix(const std::string& dir, const std::string& prefix);
void mkdir_parents(const std::string& dir);
long long walk_bytes(const std::string& dir);
void remove_tree(const std::string& dir);
std::string random_hex4();

bool pid_alive(long pid);
bool port_in_use(int port, const std::string& host = "127.0.0.1");
bool serving_ready(int port);
std::string size_text(double n);
bool model_id_ok(const std::string& s);          // [A-Za-z0-9._-]{1,120}
bool engine_folder_ok(const std::string& s);     // [0-9][A-Za-z0-9._+-]{2,120}
bool engine_family_ok(const std::string& s);     // qwen | shape:[a-z0-9_]{1,40}
bool typed_ok(const std::string& got, const std::vector<std::string>& names);

// --- subprocessos -----------------------------------------------------------
struct CmdResult { bool ok; int code; std::string text; Json json; bool has_json; std::string error; };
CmdResult run_cmd(const std::vector<std::string>& argv, int timeout_sec = 90);
Json cmd_to_json(const CmdResult& res);
CmdResult humanize(const CmdResult& res);

// --- instalacoes e modelos --------------------------------------------------
std::vector<std::string> install_dirs();
Json describe(const std::string& path);
std::vector<Json> list_models();
std::string model_path(const std::string& model_id);       // "" = ausente
Json restore_from_backup(const std::string& model_id);
std::vector<Json> list_removed_models();
Json restore_model(const std::string& model_id);
Json purge_removed_model(const std::string& model_id, const std::string& typed);
Json remove_model(const std::string& model_id, const std::string& mode, bool force,
                  const std::string& typed);

// --- motores (engines) ------------------------------------------------------
std::string components_dir();
Json list_engines(bool force);
Json remove_engine(const std::string& folder, const std::string& family, bool force,
                   const std::string& typed, const std::string& mode);
Json restore_engine(const std::string& family, const std::string& folder);

// --- ajustes do run config --------------------------------------------------
Json save_settings(const std::string& model_id, const Json& patch, bool dry_run = false);
Json preview_settings(const std::string& model_id, const Json& patch);

// --- perfis desta tela ------------------------------------------------------
std::vector<Json> list_profiles();
Json save_profile(const std::string& name, const Json& settings, const std::string& model_id);
Json load_profile(const std::string& name);
Json delete_profile(const std::string& name);

// --- job em segundo plano ---------------------------------------------------
Json job_start(const std::vector<std::string>& argv, const std::string& label);
Json job_status();

// --- servidor do modelo -----------------------------------------------------
Json serve_status();
Json serve_start(const std::string& model_id);
Json serve_stop();

// --- scanner de modelos e instalacao ----------------------------------------
Json scan_model_files(const std::string& target);
Json pick_build(const Json& scan, const std::string& family, const std::string& model);
std::vector<std::string> add_argv(const std::string& exe, const std::string& source,
                                  const Json& build, const std::string& label,
                                  const Json& context, bool vision, const std::string& folder);

// --- logs -------------------------------------------------------------------
Json log_tail(int lines);

// estado global do servidor do modelo (para o handler adotar o PID)
void serve_init();

}  // namespace strata