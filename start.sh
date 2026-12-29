#!/bin/sh
# StrataUI — compila (incremental) e abre a GUI dedicada. Sem navegador.
set -e
cd "$(dirname "$0")"

make -s qt || { echo "StrataUI: falha ao compilar." >&2; exit 1; }

exec ./build-qt/strataui "$@"