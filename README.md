# StrataUI — console dedicado do Strata

Console de configuração local do **Strata** (runtime de LLM local): um programa
dedicado em **Qt6**, sem navegador e sem servidor local. Ele edita os run configs
(`strata-<id>.json`) de cada modelo, sobe e desce os motores, instala, diagnostica
e gerencia perfis — falando direto com o comando `strata` e com os arquivos em
disco.

## Como usar

```sh
make                 # compila build-qt/strataui
./start.sh           # compila (incremental) e abre a GUI
make run             # o mesmo, via Makefile

# Captura de tela offscreen (não precisa de X/Wayland):
./build-qt/strataui --shot out.png          # aba atual
./build-qt/strataui --shot out.png 1        # aba "Adicionar modelo"
./build-qt/strataui --shot out.png 0 50     # aba 0, rolada 50%
```

As cinco abas da interface (capturas em [`docs/`](docs/)):

![Aba Ajustes do modelo](docs/qt-settings.png)
![Aba Adicionar modelo](docs/qt-add-model.png)
![Aba Servidor & acesso](docs/qt-server.png)
![Aba Diagnóstico](docs/qt-diag.png)
![Aba Sobre](docs/qt-about.png)

## O que a interface cobre

- **Todas as opções de run config do terminal `strata`**: os controles dedicados
  (contexto, KV, VRAM, paralelismo, porta, visão, MTP, spec, drafting, thinking,
  effort…) mais o catálogo completo de opções por categoria; o que não estiver no
  catálogo é alcançável pelos campos crus do run config (categoria "Bruto" —
  `args`, `env`, `user_args`), a última palavra do que o motor recebe.
- Motores (carregar/parar), instalação, diagnóstico, escan de pastas, perfis da
  tela e acesso à rede.

Nada além do que o terminal já faz: a GUI é o espelho dedicado das funções do
`strata`.

## Variáveis de ambiente

| Variável                | Efeito                                              |
|-------------------------|-----------------------------------------------------|
| `STRATAUI_RUNTIME_DIR`  | pasta de estado isolada (`.runtime` por padrão)     |
| `STRATAUI_APP_DIR`      | pasta do programa (onde `.runtime` mora por padrão) |
| `STRATA_INSTALL_DIR`    | pastas de instalação (separa por `:`)               |
| `STRATA_COMPONENTS_DIR` | pasta dos componentes (motores)                     |

## Estrutura

```
start.sh            compila e abre a GUI
src/json.hpp        parser/serializador JSON mínimo (objetos ordenados)
src/strata.hpp      declarações do domínio
src/util.cpp        caminhos, arquivos, processos, run_cmd/humanize
src/models.cpp      run configs (strata-*.json), remoção/quarentena de modelos
src/settings.cpp    save/preview de ajustes e perfis da tela
src/engines.cpp     motores (CLI `strata components` + disco, quarentena)
src/catalog.cpp     catálogo de opções
src/runtime.cpp     Job (setup em background), Serve (motor do modelo), scan, logs
qt/CMakeLists.txt   build cmake da GUI
qt/main.cpp         entrada: janela normal ou --shot offscreen
qt/api.{hpp,cpp}    chamadas diretas de domínio (sem HTTP)
qt/bridge.{hpp,cpp} thread de trabalho + fila (call assíncrono)
qt/mainwindow.*     a janela: 5 abas + toda a lógica da UI
qt/style.hpp        sistema de design escuro (QSS)
qt/json_qt.hpp      ponte sjson::Json <-> QJsonObject/QVariant
docs/               capturas de tela da GUI
```

## Compatibilidade com os arquivos em disco

- `~/.config/strata/settings.json` e `~/.strata/data/state.json` são lidos e
  gravados no mesmo formato (`indent=2`, UTF-8, escrita atômica via `.tmp` +
  `rename`, backups `.bak-AAAAMMDD-HHMMSS`), então o terminal e a GUI podem
  alternar sem corromper nada.
- O estado do motor carregado (`.runtime/serve.json`) é adotado ao reiniciar o
  programa.

## Requisitos

- Linux (usa `/proc`, `fork`, sockets POSIX).
- `cmake` (3.16+) e **Qt6** instalado com os módulos `Core`, `Gui` e `Widgets`.
- O comando `strata` no PATH (ou `~/.local/bin/strata`) para as operações que
  delegam ao próprio Strata — o console abre mesmo sem ele.
- Para capturas offscreen sem servidor gráfico, o plugin `libqoffscreen` do Qt6.

## Créditos

Desenvolvido por **DracanX**.