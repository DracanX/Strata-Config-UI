// api.hpp — as operações do StrataUI como chamadas diretas à camada de
// domínio (src/): sem HTTP, sem frontend, sem estado intermediário.
#pragma once

#include <QString>

#include "../src/json.hpp"
#include "../src/strata.hpp"

namespace api {

// GET
sjson::Json state();                          // /api/state
sjson::Json engines(bool force);              // /api/engines
sjson::Json serve();                          // /api/serve
sjson::Json profiles();                       // /api/profiles
sjson::Json job();                            // /api/job
sjson::Json doctor();                         // /api/doctor
sjson::Json logs(int lines);                  // /api/logs

// POST — modelos
sjson::Json save(const std::string& id, const sjson::Json& settings);   // /api/model/save
sjson::Json preview(const std::string& id, const sjson::Json& settings);// /api/preview
sjson::Json model_restore(const std::string& id);                       // /api/model/restore
sjson::Json model_purge(const std::string& id, const std::string& typed);
sjson::Json model_remove(const std::string& id, const std::string& mode,
                         bool force, const std::string& typed);
sjson::Json model_reset(const std::string& id, bool deep);              // /api/model/reset
sjson::Json model_terminal_profile(const std::string& id);              // /api/model/profile

// POST — perfis desta tela
sjson::Json profile_save(const std::string& name, const std::string& id, const sjson::Json& settings);
sjson::Json profile_load(const std::string& name);
sjson::Json profile_delete(const std::string& name);

// POST — motores
sjson::Json engine_remove(const std::string& folder, const std::string& family,
                          bool force, const std::string& typed, const std::string& mode);
sjson::Json engine_restore(const std::string& family, const std::string& folder);
sjson::Json engine_update(bool force);                                  // job_start

// POST — servidor do modelo
sjson::Json serve_load(const std::string& id);
sjson::Json serve_stop();

// POST — adicionar modelo
sjson::Json add_check(const std::string& path, const std::string& family, const std::string& model);
sjson::Json add_install(const std::string& path, const std::string& family, const std::string& model,
                        const std::string& label, const sjson::Json& context, bool vision);

// POST — global e Pastas
sjson::Json global_save(const sjson::Json& payload);
std::string ui_language();                     // "pt" (padrão) ou "en" — do settings global
sjson::Json reveal(const std::string& path);

// utilidades compartilhadas com a tela
sjson::Json err_msg(const std::string& message);
bool jtrue(const sjson::Json& j, const char* key);

}  // namespace api