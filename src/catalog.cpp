// catalog.cpp — dados e logica do catalogo (porta de catalog.py).
#include "catalog.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cerrno>
#include <limits.h>
#include <sstream>

namespace catalog {

namespace {

// --- construcao compacta das entradas ---------------------------------------
struct B {
    Spec s;
    explicit B(std::string key, std::string cat, std::string kind) {
        s.key = std::move(key); s.cat = std::move(cat); s.kind = std::move(kind);
    }
    B& nm(std::string v) { s.name = std::move(v); return *this; }
    B& f(std::initializer_list<const char*> v) { for (auto x : v) s.flags.push_back(x); return *this; }
    B& t(std::string v) { s.type = std::move(v); return *this; }
    B& c(std::initializer_list<const char*> v) { for (auto x : v) s.choices.push_back(x); return *this; }
    B& ck(std::string v) { s.ckey = std::move(v); return *this; }
    B& sk(std::string v) { s.skey = std::move(v); return *this; }
    B& rmin(double v) { s.has_min = true; s.min = v; return *this; }
    B& rmax(double v) { s.has_max = true; s.max = v; return *this; }
    B& h(std::string v) { s.help = std::move(v); return *this; }
    Spec operator*() const { return s; }
};

std::vector<std::pair<std::string, std::string>> categories_table() {
    return {
        {"contexto", "Mem\u00f3ria e contexto"},
        {"velocidade", "Velocidade e especula\u00e7\u00e3o"},
        {"visao", "Vis\u00e3o (imagens)"},
        {"amostragem", "Amostragem padr\u00e3o"},
        {"servidor", "Servidor do modelo"},
        {"gpu", "GPU e backends"},
        {"experimental", "Experimental (A/B do motor)"},
        {"bruto", "Argumentos crus"},
    };
}

const char* CATEGORY_INTROS[8] = {
    "Quanto de placa (VRAM) e de RAM o modelo pode ocupar, e como o contexto da conversa "
    "\u00e9 guardado. \u00c9 daqui que vem quase todo o consumo de mem\u00f3ria \u2014 ajuste com o motor parado.",
    "Como o motor gera texto: quem faz o rascunho dos pr\u00f3ximos tokens, quantos por vez, cache de "
    "prompt e atendimento em paralelo. Mais velocidade quase sempre custa VRAM.",
    "O leitor de imagens do modelo. Desligar n\u00e3o apaga nada: s\u00f3 deixa de carregar o projetor.",
    "Valores usados quando o pedido do cliente n\u00e3o manda temperatura/top_k. Tamb\u00e9m o teto de "
    "racioc\u00ednio e onde a instru\u00e7\u00e3o de esfor\u00e7o entra no prompt.",
    "Porta, log, nomes alternativos e o que o servidor faz sozinho (descarregar parado, "
    "abrir o navegador, sil\u00eancio do motor).",
    "Quais placas usar, o backend de computa\u00e7\u00e3o, cache de experts e o pipeline de prefill.",
    "Op\u00e7\u00f5es de compara\u00e7\u00e3o e diagn\u00f3stico do pr\u00f3prio motor. Sem um motivo claro (um teste "
    "que voc\u00ea est\u00e1 fazendo), deixe em branco: em branco = padr\u00e3o do Strata.",
    "O conte\u00fado literal do run config, para quando a op\u00e7\u00e3o que voc\u00ea quer n\u00e3o est\u00e1 nas "
    "outras categorias \u2014 \u00e9 a \u00faltima palavra do que o motor recebe.",
};

}  // namespace

const std::vector<Spec>& specs() {
    static const std::vector<Spec> table = [] {
        std::vector<Spec> v;
        // ---------------------------------------------------------------- contexto
        v.push_back(*B("context", "contexto", "arg")
            .f({"--max-context", "--ctx", "--context"}).t("int").rmin(2048).rmax(2097152)
            .h("Tamanho da \u201cmem\u00f3ria de conversa\u201d: quanto texto o modelo consegue ver de uma vez. "
               "Maior = prompts e hist\u00f3ricos longos, mas ocupa mais VRAM/RAM. 32768 \u2248 24 mil palavras. "
               "Se o motor n\u00e3o subir com o valor novo, volte um degrau (65536 \u2192 32768)."));
        v.push_back(*B("kv", "contexto", "arg").f({"--kv"}).t("choice")
            .c({"auto", "int8", "fp16", "fp8", "k8v4", "q4_0"})
            .h("Precis\u00e3o com que o modelo guarda o que j\u00e1 leu, para n\u00e3o reler tudo a cada token. "
               "O motor chama de int8 o que o GGML chama de Q8_0: mesma qualidade do fp16, leitura de "
               "prompt mais r\u00e1pida e metade da VRAM. fp16 \u00e9 a refer\u00eancia e a que mais gasta \u2014 \u00e9 o padr\u00e3o "
               "do motor quando o --kv n\u00e3o est\u00e1 nos argumentos (o Strata grava int8). k8v4 e q4_0 gastam "
               "menos em contexto longo; fp8 s\u00f3 funciona em placa CUDA (NVIDIA). auto = sem --kv."));
        v.push_back(*B("kv_resident", "contexto", "arg").f({"--kv-resident"}).t("int").rmin(0)
            .h("Quantas c\u00e9lulas do cache de cada camada ficam na VRAM; o resto vai para a RAM, "
               "liberando placa para os experts do modelo. 0 (padr\u00e3o) = tudo na VRAM. Um contexto "
               "menor ou igual a N n\u00e3o \u00e9 streamado."));
        v.push_back(*B("kv_grow", "contexto", "arg-bool").f({"--kv-grow"})
            .h("A VRAM do KV \u00e9 alocada s\u00f3 at\u00e9 onde as requisi\u00e7\u00f5es chegam, e o cache de experts fica "
               "com o resto (uma GPU, com --expert-profile). Padr\u00e3o: tudo do contexto \u00e9 reservado no start."));
        v.push_back(*B("prefill", "contexto", "arg").f({"--prefill"}).t("text")
            .h("Quantos tokens do seu prompt s\u00e3o lidos de uma vez. Lotes maiores aceleram prompts "
               "longos e pedem mais mem\u00f3ria. Aceita n\u00famero (4096) ou \u201cauto\u201d, \u201cauto:16384\u201d, \u201cauto:32768\u201d."));
        v.push_back(*B("vram_reserve_mib", "contexto", "arg").f({"--vram-reserve-mib"}).t("int").rmin(0).rmax(65536)
            .h("Faixa que o motor deixa livre na placa para o desktop, o navegador e o v\u00eddeo. "
               "Aumente (ex.: 1024) se a tela travar durante o uso; diminua para caber mais modelo."));
        v.push_back(*B("memory_limit_mib", "contexto", "arg").f({"--memory-limit-mib"}).t("int").rmin(0)
            .h("S\u00f3 para container/cgroup que n\u00e3o enxerga o pr\u00f3prio limite: o total de RAM que o motor "
               "pode usar. O estacionamento de conversas respeita esse teto. 0/vazio = sem teto."));
        v.push_back(*B("prompt_cache", "velocidade", "arg").f({"--prompt-cache"}).t("int").rmin(0).rmax(64)
            .h("Quantos pontos de retomada o servidor guarda entre pedidos (~118 MB de RAM cada). "
               "\u00c9 o que faz o segundo turno n\u00e3o reler tudo. 0 = rel\u00ea o prompt do come\u00e7o sempre."));
        v.push_back(*B("prompt_cache_every", "velocidade", "arg").f({"--prompt-cache-every"}).t("int").rmin(0)
            .h("Al\u00e9m dos checkpoints por turno, guarda um a cada N tokens novos do prompt "
               "(padr\u00e3o 16384; 0 = desliga)."));
        v.push_back(*B("prompt_cache_spread", "velocidade", "arg-bool").f({"--prompt-cache-spread"})
            .h("Distribui os checkpoints para tr\u00e1s a partir do fim da conversa (densos perto do fim) "
               "em vez de guardar s\u00f3 os mais recentes. Ajuda quando o cliente reescreve o hist\u00f3rico."));
        v.push_back(*B("conversation_cache_mib", "contexto", "arg").f({"--conversation-cache-mib"}).t("int").rmin(0)
            .h("Or\u00e7amento de RAM para guardar conversas em espera entre requisi\u00e7\u00f5es (padr\u00e3o: calculado "
               "da RAM livre, at\u00e9 8192). 0 = desligado: conversa trocada recome\u00e7a do zero."));
        v.push_back(*B("conversation_cache_slots", "contexto", "arg").f({"--conversation-cache-slots"}).t("int").rmin(0).rmax(64)
            .h("Quantas conversas podem ficar guardadas na RAM ao mesmo tempo (padr\u00e3o 4)."));
        v.push_back(*B("conversation_cache_min_free_mib", "contexto", "arg").f({"--conversation-cache-min-free-mib"}).t("int").rmin(0)
            .h("Piso de RAM que o servidor mantém livre ao guardar, salvar ou trazer de volta uma "
               "conversa (padr\u00e3o 2560). Evita for\u00e7ar swap."));
        v.push_back(*B("idle_unload_s", "servidor", "config").ck("idle_unload_s").t("num").rmin(0)
            .h("Descarrega o modelo da VRAM depois deste tempo sem pedidos e recarrega no pr\u00f3ximo "
               "(0/vazio = nunca). Bom para dividir a placa com jogos; o primeiro pedido fica mais lento."));
        v.push_back(*B("lazy_load", "servidor", "config").ck("lazy_load").t("bool")
            .h("Come\u00e7a sem carregar o modelo; o primeiro pedido paga o carregamento. S\u00f3 texto "
               "(n\u00e3o vale para modelos com vis\u00e3o)."));
        v.push_back(*B("fit_max_tokens", "amostragem", "config").ck("fit_max_tokens").t("bool")
            .h("Encurta um max_tokens que n\u00e3o cabe no contexto restante (ligado por padr\u00e3o). "
               "Desligado: devolve erro 400 como o llama.cpp."));
        // --------------------------------------------------------------- velocidade
        v.push_back(*B("mtp", "velocidade", "mtp").t("choice").c({"auto", "on", "off"})
            .h("Um segundo passe leve que adivinha os pr\u00f3ximos tokens e deixa ao modelo s\u00f3 conferir: "
               "acelera quando acerta. Custa ~1 GB de VRAM, tirados do cache de experts. off desliga a "
               "camada (o motor ainda adivinha pelo texto j\u00e1 escrito); auto decide pelo hardware."));
        v.push_back(*B("mtp_spec", "velocidade", "config").ck("qwen4_mtp_spec").t("int").rmin(1).rmax(8)
            .h("Quantos tokens o rascunho prop\u00f5e por vez, antes de o modelo conferir a janela inteira. "
               "\u00c9 o mesmo n\u00famero que o motor chama de --spec K: o Strata grava nesta chave e escreve "
               "--spec K ao iniciar (padr\u00e3o 3). Acima de 4 raramente ajuda, porque a janela \u00e9 conferida "
               "de qualquer jeito."));
        v.push_back(*B("spec", "velocidade", "arg").f({"--spec"}).t("int").rmin(1).rmax(16)
            .h("O mesmo n\u00famero de \u201cTokens por verifica\u00e7\u00e3o\u201d, gravado direto nos argumentos. Com o rascunho "
               "ligado o Strata substitui esta flag pelo valor de qwen4_mtp_spec; com o rascunho desligado "
               "\u00e9 esta que vale (um pack nativo exige 2 ou mais)."));
        v.push_back(*B("spec_min_p", "velocidade", "arg").f({"--spec-min-p"}).t("num").rmin(0).rmax(1)
            .h("Qu\u00e3o segura a camada de rascunho precisa estar para esticar a janela com mais um palpite "
               "(o start com rascunho grava 0.5). Menor = tenta mais; maior = s\u00f3 quando vale a pena."));
        v.push_back(*B("batch", "velocidade", "arg").nm("--parallel")
            .f({"--batch", "--slots", "--parallel"}).t("int").rmin(1).rmax(8)
            .h("Quantas requisi\u00e7\u00f5es o motor decodifica juntas, cada uma com sua sess\u00e3o (2..8 normalmente). "
               "Cada vaga custa VRAM parecida com a principal. Vazio/1 = um pedido por vez."));
        v.push_back(*B("batch_mtp", "velocidade", "arg-bool").f({"--batch-mtp"})
            .h("Com --batch: cada vaga tamb\u00e9m confere uma proposta de MTP por janela. Precisa de MTP "
               "ligado, --spec e VRAM por vaga."));
        v.push_back(*B("suffix_draft", "velocidade", "arg").f({"--suffix-draft"}).t("int").rmin(0)
            .h("Aproveita uma repeti\u00e7\u00e3o anterior dos \u00faltimos N+ tokens do contexto para propor texto "
               "(padr\u00e3o 3; 0 = s\u00f3 MTP). \u00d3timo em edi\u00e7\u00f5es/c\u00f3digo, indiferente em conversa livre."));
        v.push_back(*B("lookup_max_t", "velocidade", "arg").f({"--lookup-max-t"}).t("int").rmin(0).rmax(16)
            .h("At\u00e9 quantos tokens o \u201cprompt lookup\u201d tenta casar com o hist\u00f3rico (0 = desliga). "
               "Cada tamanho extra custa mem\u00f3ria (uns 20-35 MiB de VRAM)."));
        v.push_back(*B("mtp_max_t", "velocidade", "arg").f({"--mtp-max-t"}).t("int").rmin(0).rmax(16)
            .h("Limita as janelas do MTP a M tokens (0 = igual ao --spec). Janelas maiores passam a vir "
               "do lookup de sufixo."));
        v.push_back(*B("short_read", "velocidade", "arg").f({"--short-read"}).t("int").rmin(0)
            .h("L\u00ea at\u00e9 N tokens novos pelo caminho de decodifica\u00e7\u00e3o em vez do lote de prompt (padr\u00e3o 64). "
               "Ajuda em mensagens curtas; 0 desliga."));
        v.push_back(*B("drafting", "velocidade", "config").ck("drafting").t("choice")
            .c({"auto", "mtp", "dflash2", "off"})
            .h("Qual drafter prop\u00f5e os tokens adiantados: mtp (o MTP do pr\u00f3prio modelo), dflash2 "
               "(pacote DFlash2) ou off; auto (padr\u00e3o) deixa o Strata decidir pela placa. \u00c9 a escolha "
               "salva pelo passo de Drafting do Terminal. Em Qwen4, quem desliga mesmo a camada de "
               "rascunho \u00e9 mtp: false (ou qwen4_mtp_mode = off) \u2014 esta chave s\u00f3 escolhe o drafter."));
        v.push_back(*B("thinking", "velocidade", "config").ck("thinking").t("choice").c({"on", "off"})
            .h("Permite que o modelo pense em etapas antes de responder. Ligado responde melhor em "
               "tarefas dif\u00edceis e gasta mais tokens (mais lento e mais quente)."));
        v.push_back(*B("effort", "velocidade", "config").ck("effort").t("choice")
            .c({"off", "low", "high", "xhigh"})
            .h("Quanto o modelo deve \u201cse esfor\u00e7ar\u201d quando pensa. high \u00e9 o padr\u00e3o dos Qwen4; xhigh "
               "raciocina mais e demora mais; low/off respondem direto."));
        // -------------------------------------------------------------------- visao
        v.push_back(*B("vision", "visao", "arg-bool").f({"--vision"})
            .h("Carrega o leitor de imagens junto do modelo, para pedidos com foto/print. Desligado "
               "economiza VRAM e o modelo s\u00f3 responde texto. O leitor continua instalado."));
        // --------------------------------------------------------------- amostragem
        v.push_back(*B("sampling.temperature", "amostragem", "sampling").sk("temperature").t("num").rmin(0)
            .h("Usada quando o pedido n\u00e3o manda temperatura. 0 = sempre a resposta mais prov\u00e1vel "
               "(determin\u00edstico); 0.7 \u00e9 conversa; acima de 1.2 vira criativo/inst\u00e1vel."));
        v.push_back(*B("sampling.top_p", "amostragem", "sampling").sk("top_p").t("num").rmin(0).rmax(1)
            .h("Corta a cauda improv\u00e1vel: s\u00f3 considera tokens que somam p de probabilidade. "
               "0.9-0.95 \u00e9 o usual; 1 = sem corte."));
        v.push_back(*B("sampling.top_k", "amostragem", "sampling").sk("top_k").t("int").rmin(1).rmax(64)
            .h("Considera s\u00f3 os K tokens mais prov\u00e1veis a cada passo (padr\u00e3o do modelo costuma ser 40). "
               "Menor = mais previs\u00edvel."));
        v.push_back(*B("sampling.min_p", "amostragem", "sampling").sk("min_p").t("num").rmin(0).rmax(1)
            .h("Descarta tokens com probabilidade abaixo de p\u00d7 (probabilidade do melhor). "
               "Uma alternativa mais est\u00e1vel ao top_p."));
        v.push_back(*B("reasoning_budget_tokens", "amostragem", "config").ck("reasoning_budget_tokens").t("int").rmin(0)
            .h("Limita o \u201cpensamento\u201d de cada pedido a este tanto de tokens (0/vazio = sem teto). "
               "\u00c9 o freio para o modelo n\u00e3o pensar por minutos em perguntas simples."));
        v.push_back(*B("effort_position", "amostragem", "config").ck("effort_position").t("choice")
            .c({"start", "end"})
            .h("Onde a marca de esfor\u00e7o entra no prompt: start (padr\u00e3o, antes de tudo) ou end "
               "(no fim, o que preserva o cache do prompt quando o esfor\u00e7o muda)."));
        v.push_back(*B("anthropic_thinking", "amostragem", "config").ck("anthropic_thinking").t("choice")
            .c({"model", "on_request"})
            .h("Pedidos no formato Anthropic que n\u00e3o pedem thinking: pensam como o modelo (model) ou "
               "n\u00e3o pensam (on_request)."));
        // ----------------------------------------------------------------- servidor
        v.push_back(*B("port", "servidor", "config").ck("port").t("int").rmin(1024).rmax(65535)
            .h("Endere\u00e7o local onde o modelo \u00e9 servido (padr\u00e3o 8080 \u2014 a porta padr\u00e3o do servidor "
               "do modelo). Mudar aqui exige reiniciar o motor."));
        v.push_back(*B("log", "servidor", "config").ck("log").t("text")
            .h("Onde o motor escreve o log desta execu\u00e7\u00e3o. Vazio = o nome padr\u00e3o ao lado do run config. "
               "A aba de diagn\u00f3stico l\u00ea este arquivo."));
        v.push_back(*B("aliases", "servidor", "config").ck("aliases").t("names")
            .h("Outros nomes que o servidor aceita e lista (separados por v\u00edrgula), para clientes que "
               "pedem um id fixo. Vazio = s\u00f3 o id do run config."));
        v.push_back(*B("open_browser", "servidor", "config").ck("open_browser").t("bool")
            .h("Abre a p\u00e1gina de chat do Strata sozinho quando o modelo termina de carregar."));
        v.push_back(*B("engine_silence_s", "servidor", "config").ck("engine_silence_s").t("num").rmin(0)
            .h("Encerra um pedido quando o motor fica este tempo calado (padr\u00e3o 300; 0 = esperar sempre). "
               "Evita requisi\u00e7\u00e3o pendurada quando a placa trava."));
        v.push_back(*B("api_monitor", "servidor", "config").ck("api_monitor").t("bool")
            .h("Mant\u00e9m em mem\u00f3ria os \u00faltimos 100 pedidos e respostas, para depurar integra\u00e7\u00f5es."));
        v.push_back(*B("turn_token", "servidor", "arg").f({"--turn-token"}).t("int").rmin(0)
            .h("Token que marca o come\u00e7o da fala do usu\u00e1rio (padr\u00e3o 248045, <|im_start|>). S\u00f3 mude com "
               "template de chat diferente."));
        v.push_back(*B("tail_role_token", "servidor", "arg").f({"--tail-role-token"}).t("int").rmin(-1)
            .h("Um turno deste papel logo antes do \u00faltimo fica fora do checkpoint da conversa "
               "(padr\u00e3o -1 = desligado)."));
        // ---------------------------------------------------------------------- gpu
        v.push_back(*B("gpu", "gpu", "arg").f({"--gpu"}).t("text")
            .h("GPUs separadas por v\u00edrgula (\u00edndices do sistema). Vazio = todas as vis\u00edveis. Serve para "
               "deixar uma placa livre ou dividir camadas."));
        v.push_back(*B("backend", "gpu", "config").ck("backend").t("choice").c({"hip", "nvidia", "vulkan", "auto"})
            .h("Stack de GPU que o run config espera: hip (AMD), nvidia (CUDA), vulkan ou auto. O setup "
               "j\u00e1 grava o certo \u2014 trocar sem trocar o componente quebra o start."));
        v.push_back(*B("expert_cache", "gpu", "arg").f({"--expert-cache"}).t("text")
            .h("Como os experts do MoE ficam na placa: auto deixa o motor dimensionar; um n\u00famero fixa "
               "quantos cabem. Mais experts na VRAM = mais r\u00e1pido, menos espa\u00e7o para o contexto."));
        v.push_back(*B("prefill_pipe", "gpu", "arg").f({"--prefill-pipe"}).t("int").rmin(0)
            .h("Em split de camadas entre GPUs: dimensiona os lotes do prompt para as etapas lerem juntas. "
               "0 = desligado (padr\u00e3o); 1 equilibra os buffers."));
        v.push_back(*B("vram_elastic", "gpu", "arg-bool").f({"--vram-elastic"})
            .h("O cache de experts vive em segmentos que o servidor devolve para outros programas entre "
               "requisi\u00e7\u00f5es e retoma depois (opt-in; NVIDIA)."));
        // -------------------------------------------------------------- experimental
        v.push_back(*B("deterministic", "experimental", "arg-bool").f({"--deterministic"})
            .h("Mesmo prompt e ajustes d\u00e3o sempre a mesma resposta (todo expert perdido \u00e9 calculado na "
               "GPU). Mais lento; bom para comparar builds."));
        v.push_back(*B("no_capture", "experimental", "arg-bool").f({"--no-capture"})
            .h("Executa as camadas direto em vez de reexecutar grafos capturados. Diagn\u00f3stico de bug."));
        v.push_back(*B("shared_late", "experimental", "arg-bool").f({"--shared-late"})
            .h("A/B: roda o expert compartilhado depois do pool de CPU, em vez de sobreposto a ele."));
        v.push_back(*B("keep_canonical", "experimental", "arg-bool").f({"--keep-canonical"})
            .h("A/B: carrega tamb\u00e9m as c\u00f3pias can\u00f4nicas dos tensores servidos nativamente. Gasta muito "
               "mais VRAM \u2014 s\u00f3 para compara\u00e7\u00e3o."));
        v.push_back(*B("stats", "experimental", "arg-bool").f({"--stats"})
            .h("Imprime o detalhamento por est\u00e1gio no log. Diagn\u00f3stico de desempenho."));
        v.push_back(*B("stage_timing", "experimental", "arg-bool").f({"--stage-timing"})
            .h("Divis\u00e3o de kernels por est\u00e1gio. N\u00e3o \u00e9 perfil de tempo \u2014 combine com --gpu-only-full."));
        v.push_back(*B("trim_stage_weights", "experimental", "arg-bool").f({"--trim-stage-weights"})
            .h("Em split de camadas (padr\u00e3o): cada GPU carrega s\u00f3 os pesos densos das suas camadas."));
        v.push_back(*B("pipeline_windows", "experimental", "arg").f({"--pipeline-windows"}).t("int").rmin(0).rmax(2)
            .h("Split de duas GPUs: 1 sobrep\u00f5e as leituras curtas do prompt, 2 sobrep\u00f5e tamb\u00e9m o decode. "
               "0 desliga."));
        // ------------------------------------------------------------------- bruto
        v.push_back(*B("args", "bruto", "raw-args").t("text")
            .h("A linha de comando crua que o Strata passa ao motor \u2014 \u00e9 a fonte da verdade do que roda. "
               "Use para algo que n\u00e3o esteja nas outras categorias."));
        v.push_back(*B("env", "bruto", "raw-env").t("text")
            .h("Uma por linha, no formato NOME=valor (ex.: STRATA_KV_GROW=1). Vazio = nenhuma extra."));
        v.push_back(*B("user_args", "bruto", "raw-user-args").t("text")
            .h("Flags que voc\u00ea/presets acrescentaram e que o setup carrega adiante, separadas por espa\u00e7o. "
               "Vazio = nenhuma."));
        return v;
    }();
    return table;
}

namespace {

// Opcoes que ja tem campo proprio no HTML (o catalogo so mostra as demais).
const std::vector<std::string>& handmade() {
    static const std::vector<std::string> set = {
        "context", "kv", "kv_resident", "prefill", "vram_reserve_mib", "vision", "mtp",
        "mtp_spec", "spec", "batch", "port", "drafting", "thinking", "effort", "log"};
    return set;
}
bool is_handmade(const std::string& key) {
    const auto& set = handmade();
    for (const auto& k : set) if (k == key) return true;
    return false;
}

const Spec* spec_for(const std::string& key) {
    // ALIASES do catalog.py: parallel -> batch, vram_reserve -> vram_reserve_mib
    std::string target = key;
    if (target == "parallel") target = "batch";
    else if (target == "vram_reserve") target = "vram_reserve_mib";
    for (const auto& s : specs())
        if (s.key == target) return &s;
    return nullptr;
}

std::string arg_value(const std::vector<std::string>& args, const std::vector<std::string>& flags) {
    for (const auto& flag : flags) {
        for (size_t i = 0; i + 1 < args.size(); ++i) {
            if (args[i] == flag) return args[i + 1];
        }
    }
    return "";   // vazio = ausente (Python: None)
}
bool has_arg_value(const std::vector<std::string>& args, const std::vector<std::string>& flags) {
    for (const auto& flag : flags)
        for (size_t i = 0; i + 1 < args.size(); ++i)
            if (args[i] == flag) return true;
    return false;
}

std::vector<std::string> args_of(const Json& cfg) {
    std::vector<std::string> out;
    const Json* a = cfg.find("args");
    if (a && a->is_array())
        for (const auto& item : a->a) out.push_back(item.to_display());
    return out;
}

// Troca a flag (e o valor que a segue) por flags[0] + value; value null remove a flag.
std::vector<std::string> set_flag(std::vector<std::string> args, const std::vector<std::string>& flags,
                                  const Json& value) {
    std::vector<std::string> out;
    for (size_t i = 0; i < args.size();) {
        const std::string& token = args[i];
        bool is_flag = false;
        for (const auto& f : flags) if (f == token) { is_flag = true; break; }
        if (is_flag) {
            ++i;
            if (i < args.size() && args[i].rfind("--", 0) != 0) ++i;
            continue;
        }
        out.push_back(token);
        ++i;
    }
    if (!value.is_null()) {
        out.push_back(flags[0]);
        out.push_back(value.to_display());
    }
    return out;
}

// Converte e valida o que veio da tela. Devolve (valor[, erro]); valor null = nao escrito.
bool typed(const Spec& spec, const Json& raw, Json& out, std::string& err) {
    const std::string& label = ref_name(spec);
    if (spec.kind == "arg-bool" || spec.type == "bool") {
        out = Json::boolean(raw.is_bool() && raw.as_bool());
        return true;
    }
    if (raw.is_null()) { out = Json::null(); return true; }
    std::string text = raw.to_display();
    // strip
    size_t b = text.find_first_not_of(" \t\r\n");
    size_t e = text.find_last_not_of(" \t\r\n");
    text = (b == std::string::npos) ? "" : text.substr(b, e - b + 1);
    if (text.empty()) { out = Json::null(); return true; }
    if (spec.kind.rfind("raw-", 0) == 0) { out = Json::string(text); return true; }
    if (spec.type == "int") {
        std::string norm = text;
        for (auto& ch : norm) if (ch == ',') ch = '.';
        errno = 0;
        double value = std::strtod(norm.c_str(), nullptr);
        if (errno != 0 || std::isnan(value) || std::isinf(value)) {
            err = label + ": informe um numero inteiro (recebi " + py_repr(text) + ")";
            return false;
        }
        long long number = (long long)value;      // int(float(...)) trunca
        if (spec.has_min && (double)number < spec.min) {
            err = label + ": o minimo e " + (spec.min == (long long)spec.min ? std::to_string((long long)spec.min) : Json::format_double(spec.min));
            return false;
        }
        if (spec.has_max && (double)number > spec.max) {
            err = label + ": o maximo e " + (spec.max == (long long)spec.max ? std::to_string((long long)spec.max) : Json::format_double(spec.max));
            return false;
        }
        out = Json::integer(number);
        return true;
    }
    if (spec.type == "num") {
        std::string norm = text;
        for (auto& ch : norm) if (ch == ',') ch = '.';
        errno = 0;
        double value = std::strtod(norm.c_str(), nullptr);
        if (errno != 0 || std::isnan(value) || std::isinf(value)) {
            err = label + ": informe um numero (recebi " + py_repr(text) + ")";
            return false;
        }
        out = Json::real(value);
        return true;
    }
    if (spec.type == "names") {
        Json arr = Json::array();
        size_t start = 0;
        while (true) {
            size_t comma = text.find(',', start);
            std::string part = (comma == std::string::npos) ? text.substr(start) : text.substr(start, comma - start);
            size_t pb = part.find_first_not_of(" \t");
            size_t pe = part.find_last_not_of(" \t");
            std::string item = (pb == std::string::npos) ? "" : part.substr(pb, pe - pb + 1);
            if (!item.empty()) arr.a.push_back(Json::string(item));
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
        out = arr.a.empty() ? Json::null() : std::move(arr);
        return true;
    }
    if (!spec.choices.empty()) {
        bool ok = false;
        for (const auto& choice : spec.choices) if (choice == text) { ok = true; break; }
        if (!ok) {
            std::string joined;
            for (size_t i = 0; i < spec.choices.size(); ++i) {
                if (i) joined += ", ";
                joined += spec.choices[i];
            }
            err = label + ": use um destes valores \u2014 " + joined;
            return false;
        }
    }
    out = Json::string(text);
    return true;
}

Json value_of(const Json& cfg, const Spec& spec) {
    std::vector<std::string> args = args_of(cfg);
    const std::string& kind = spec.kind;
    if (kind == "arg") {
        if (!has_arg_value(args, spec.flags)) return Json::null();
        std::string raw = arg_value(args, spec.flags);
        if (spec.type == "int") {
            bool digits = !raw.empty();
            for (char c : raw) if (c < '0' || c > '9') { digits = false; break; }
            if (digits) {
                // strtoll em vez de stoll: valor gigante no run config nao pode lancar
                errno = 0;
                long long v = std::strtoll(raw.c_str(), nullptr, 10);
                if (errno == ERANGE) v = LLONG_MAX;
                return Json::integer(v);
            }
            return Json::string(raw);
        }
        if (spec.type == "num") {
            std::string norm = raw;
            for (auto& ch : norm) if (ch == ',') ch = '.';
            errno = 0;
            char* endp = nullptr;
            double value = std::strtod(norm.c_str(), &endp);
            if (errno == 0 && endp && *endp == '\0' && !norm.empty()) return Json::real(value);
            return Json::string(raw);
        }
        return Json::string(raw);
    }
    if (kind == "arg-bool") {
        for (const auto& a : args)
            for (const auto& f : spec.flags)
                if (a == f) return Json::boolean(true);
        return Json::boolean(false);
    }
    if (kind == "config") {
        const Json* v = cfg.find(spec.ckey);
        return v ? *v : Json::null();
    }
    if (kind == "sampling") {
        const Json* block = cfg.find("sampling");
        if (block && block->is_object()) {
            const Json* v = block->find(spec.skey);
            return v ? *v : Json::null();
        }
        return Json::null();
    }
    if (kind == "mtp") {
        const Json* v = cfg.find("qwen4_mtp_mode");
        if (v && !v->is_null() && !v->to_display().empty()) return *v;
        for (const auto& a : args) if (a == "--mtp") return Json::string("on");
        return Json::string("auto");
    }
    if (kind == "raw-args") {
        std::string joined;
        for (size_t i = 0; i < args.size(); ++i) {
            if (i) joined += " ";
            joined += args[i];
        }
        return Json::string(joined);
    }
    if (kind == "raw-env") {
        const Json* env = cfg.find("env");
        Json out = Json::string("");
        std::string joined;
        if (env && env->is_object()) {
            for (const auto& kv : env->o) {
                if (!joined.empty()) joined += "\n";
                joined += kv.first + "=" + kv.second.to_display();
            }
        }
        out = Json::string(joined);
        return out;
    }
    if (kind == "raw-user-args") {
        const Json* items = cfg.find("user_args");
        std::string joined;
        if (items && items->is_array()) {
            for (size_t i = 0; i < items->a.size(); ++i) {
                if (i) joined += " ";
                joined += items->a[i].to_display();
            }
        }
        return Json::string(joined);
    }
    return Json::null();
}

std::vector<std::string> split_words(const std::string& text) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && isspace((unsigned char)text[i])) ++i;
        size_t start = i;
        while (i < text.size() && !isspace((unsigned char)text[i])) ++i;
        if (i > start) out.push_back(text.substr(start, i - start));
    }
    return out;
}

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t nl = text.find('\n', start);
        if (nl == std::string::npos) { out.push_back(text.substr(start)); break; }
        out.push_back(text.substr(start, nl - start));
        start = nl + 1;
    }
    return out;
}

std::string strip(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    size_t e = s.find_last_not_of(" \t\r\n");
    return (b == std::string::npos) ? "" : s.substr(b, e - b + 1);
}

std::string to_lower(std::string s) {
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

}  // namespace

std::string ref_name(const Spec& spec) {
    if (!spec.name.empty()) return spec.name;
    if ((spec.kind == "arg" || spec.kind == "arg-bool") && !spec.flags.empty()) return spec.flags[0];
    if (spec.kind == "config") return spec.ckey;
    if (spec.kind == "sampling") return "sampling." + spec.skey;
    if (spec.kind == "mtp") return "qwen4_mtp_mode";
    if (spec.kind == "raw-args") return "args";
    if (spec.kind == "raw-env") return "env";
    if (spec.kind == "raw-user-args") return "user_args";
    return spec.key;
}

Json catalog_view() {
    Json out = Json::object();
    // opcoes visiveis (fora das que tem campo proprio no HTML)
    std::vector<const Spec*> options;
    std::vector<std::string> used_cats;
    for (const auto& s : specs()) {
        if (is_handmade(s.key)) continue;
        options.push_back(&s);
        bool found = false;
        for (const auto& c : used_cats) if (c == s.cat) { found = true; break; }
        if (!found) used_cats.push_back(s.cat);
    }
    Json cats = Json::array();
    auto cat_table = categories_table();
    for (const auto& kv : cat_table) {
        bool used = false;
        for (const auto& c : used_cats) if (c == kv.first) { used = true; break; }
        if (!used) continue;
        std::string intro;
        for (size_t i = 0; i < cat_table.size(); ++i)
            if (cat_table[i].first == kv.first) intro = CATEGORY_INTROS[i];
        Json cat = Json::object();
        cat.set("id", Json::string(kv.first));
        cat.set("title", Json::string(kv.second));
        cat.set("intro", Json::string(intro));
        cats.a.push_back(std::move(cat));
    }
    Json opts = Json::array();
    for (const Spec* s : options) {
        Json o = Json::object();
        o.set("key", Json::string(s->key));
        o.set("cat", Json::string(s->cat));
        o.set("label", Json::string(ref_name(*s)));
        o.set("kind", Json::string(s->kind));
        if (!s->name.empty()) o.set("name", Json::string(s->name));
        if (!s->flags.empty()) {
            Json flags = Json::array();
            for (const auto& f : s->flags) flags.a.push_back(Json::string(f));
            o.set("flags", std::move(flags));
        }
        if (!s->type.empty()) o.set("type", Json::string(s->type));
        if (s->has_min) o.set("min", s->min == (long long)s->min ? Json::integer((long long)s->min) : Json::real(s->min));
        if (s->has_max) o.set("max", s->max == (long long)s->max ? Json::integer((long long)s->max) : Json::real(s->max));
        if (!s->choices.empty()) {
            Json choices = Json::array();
            for (const auto& c : s->choices) choices.a.push_back(Json::string(c));
            o.set("choices", std::move(choices));
        }
        if (!s->ckey.empty()) o.set("ckey", Json::string(s->ckey));
        if (!s->skey.empty()) o.set("skey", Json::string(s->skey));
        o.set("help", Json::string(s->help));
        opts.a.push_back(std::move(o));
    }
    out.set("categories", std::move(cats));
    out.set("options", std::move(opts));
    return out;
}

Json extras_of(const Json& cfg) {
    Json out = Json::object();
    for (const auto& s : specs()) {
        if (is_handmade(s.key)) continue;
        out.set(s.key, value_of(cfg, s));
    }
    return out;
}

std::pair<std::vector<std::string>, std::vector<std::string>>
apply_patch(Json& cfg, const Json& patch) {
    std::vector<std::string> args = args_of(cfg);
    std::vector<std::string> errors;
    if (!patch.is_object()) return {args, errors};

    // as chaves "raw" definem a base e precisam ser aplicadas PRIMEIRO; as
    // demais opcoes se aplicam por cima (se os args brutos viessem por último,
    // apagariam as edicoes estruturais feitas depois deles)
    std::vector<std::pair<std::string, const Json*>> iteration;
    iteration.reserve(patch.o.size());
    for (const auto& kv : patch.o) {
        const Spec* s = spec_for(kv.first);
        if (s && s->kind.rfind("raw-", 0) == 0) iteration.emplace_back(kv.first, &kv.second);
    }
    for (const auto& kv : patch.o) {
        const Spec* s = spec_for(kv.first);
        if (!s || s->kind.rfind("raw-", 0) != 0) iteration.emplace_back(kv.first, &kv.second);
    }

    for (const auto& entry : iteration) {
        const std::string& key = entry.first;
        const Json& raw = *entry.second;
        const Spec* spec = spec_for(key);
        if (spec == nullptr) continue;
        Json value;
        std::string err;
        if (!typed(*spec, raw, value, err)) { errors.push_back(err); continue; }
        const std::string& kind = spec->kind;
        if (kind == "arg") {
            args = set_flag(std::move(args), spec->flags, value);
        } else if (kind == "arg-bool") {
            if (value.is_bool() && value.as_bool()) {
                bool found = false;
                for (const auto& a : args) if (a == spec->flags[0]) { found = true; break; }
                if (!found) args.push_back(spec->flags[0]);
            } else {
                std::vector<std::string> kept;
                for (const auto& a : args) if (a != spec->flags[0]) kept.push_back(a);
                args = std::move(kept);
            }
        } else if (kind == "config") {
            if (value.is_null()) cfg.remove(spec->ckey);
            else cfg.set(spec->ckey, value);
        } else if (kind == "sampling") {
            const Json* block = cfg.find("sampling");
            Json blk = (block && block->is_object()) ? *block : Json::object();
            if (value.is_null()) blk.remove(spec->skey);
            else blk.set(spec->skey, value);
            cfg.set("sampling", std::move(blk));
        } else if (kind == "mtp") {
            std::string mode = to_lower(strip(raw.is_null() ? "" : raw.to_display()));
            if (mode != "on" && mode != "off" && mode != "auto") {
                errors.push_back("MTP: use on, off ou auto");
                continue;
            }
            cfg.set("qwen4_mtp_mode", Json::string(mode));
            if (mode == "on") {
                bool found = false;
                for (const auto& a : args) if (a == "--mtp") { found = true; break; }
                if (!found) args.push_back("--mtp");
            } else {
                std::vector<std::string> kept;
                for (const auto& a : args) if (a != "--mtp") kept.push_back(a);
                args = std::move(kept);
            }
        } else if (kind == "raw-args") {
            if (!value.is_null()) args = split_words(value.to_display());
        } else if (kind == "raw-env") {
            Json env = Json::object();
            for (const auto& line : split_lines(value.is_null() ? "" : value.to_display())) {
                size_t eq = line.find('=');
                std::string name = (eq == std::string::npos) ? line : line.substr(0, eq);
                std::string val = (eq == std::string::npos) ? "" : line.substr(eq + 1);
                if (!strip(name).empty()) env.set(strip(name), Json::string(strip(val)));
            }
            if (!env.o.empty()) cfg.set("env", std::move(env));
            else cfg.remove("env");
        } else if (kind == "raw-user-args") {
            std::string text = value.is_null() ? "" : value.to_display();
            if (!text.empty()) {
                Json arr = Json::array();
                for (const auto& w : split_words(text)) arr.a.push_back(Json::string(w));
                cfg.set("user_args", std::move(arr));
            } else {
                cfg.remove("user_args");
            }
        }
    }
    return {args, errors};
}

}  // namespace catalog