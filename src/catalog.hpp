// catalog.hpp — catalogo das opcoes de configuracao do Strata (porta de catalog.py).
// Fonte unica das opcoes do motor: categoria, rotulo oficial, descricao e validacao.
#pragma once

#include <string>
#include <vector>
#include <utility>
#include "json.hpp"

using namespace sjson;

struct Spec {
    std::string key;          // chave interna do catalogo
    std::string cat;          // categoria
    std::string name;         // rotulo oficial forcado (raro; ex. "--parallel")
    std::string label;        // preenchido por ref_name()
    std::string kind;         // arg | arg-bool | config | sampling | mtp | raw-args | raw-env | raw-user-args
    std::string type;         // int | num | text | bool | choice | names | ""
    std::vector<std::string> flags;    // flags do motor
    std::vector<std::string> choices;  // valores aceitos
    std::string ckey;         // chave do run config (kind config)
    std::string skey;         // chave do bloco sampling (kind sampling)
    bool has_min = false;
    double min = 0.0;
    bool has_max = false;
    double max = 0.0;
    std::string help;
};

namespace catalog {

const std::vector<Spec>& specs();

// Nome oficial da opcao: a flag do motor ou a chave do run config. Nada traduzido.
std::string ref_name(const Spec& spec);

// O catalogo como a tela consome (sem as opcoes que ja tem campo proprio no HTML).
Json catalog_view();

// Valores atuais das opcoes que a tela desenha sozinha.
Json extras_of(const Json& cfg);

// Aplica as opcoes do catalogo no cfg (em memoria). Devolve (args, erros).
std::pair<std::vector<std::string>, std::vector<std::string>>
apply_patch(Json& cfg, const Json& patch);

}  // namespace catalog