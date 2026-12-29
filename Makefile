# StrataUI — programa dedicado em Qt6 para configurar o Strata.
#
#   make                     compila a GUI em build-qt/strataui
#   make run                 compila (incremental) e abre a GUI
#   make shot SHOT=out.png   captura offscreen (teste)
#        TAB=0 SCROLL=0      (aba e rolagem da página, em %)
#   make clean               remove o build
#
# Não depende de navegador: a GUI é Qt6 Widgets e fala direto com o comando
# strata e com os arquivos em disco.

all: qt

qt:
	cmake -S qt -B build-qt -DCMAKE_BUILD_TYPE=Release
	cmake --build build-qt -j

run: qt
	./build-qt/strataui

# Renderiza uma captura de tela offscreen da GUI (sem precisar de X/Wayland).
SHOT ?= shot.png
TAB ?= 0
SCROLL ?= 0
shot: qt
	./build-qt/strataui --shot $(SHOT) $(TAB) $(SCROLL)

clean:
	rm -rf build-qt

.PHONY: all qt run shot clean