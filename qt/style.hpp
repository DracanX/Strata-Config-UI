// style.hpp — design system do StrataUI (Qt6).
//
// Paleta alinhada ao tema escuro do sistema (KDE Breeze Dark):
//   superfícies frias e neutras (#17191c → #26292d), um único acento
//   (#3daee9, o highlight do Breeze) e cores semânticas suaves para
//   sucesso / aviso / perigo. Tipografia: Noto Sans (a do sistema) e
//   Noto Sans Mono para comandos e logs.
//
// Hierarquia visual:
//   · cartões (#212428) sobre o fundo do app (#17191c);
//   · entradas recuadas (#1a1d20) com borda sutil;
//   · título de seção em negrito, apoio em cinza, dicas longas em tooltip;
//   · um botão primário por agrupamento (acento), o resto secundário.
#pragma once

namespace app_style {

inline const char* qss = R"QSS(
/* ================================================================ base */
QWidget {
    background: #17191c;
    color: #eef1f3;
    font-family: "Noto Sans", "Segoe UI", sans-serif;
    font-size: 10pt;
    selection-background-color: #27455a;
    selection-color: #eef1f3;
}
QMainWindow::separator { background: #26292d; width: 1px; height: 1px; }
/* rótulos não têm superfície própria: herdam o fundo do cartão/sidebar.
   Sem esta regra o seletor de tipo base pintaria um retângulo escuro
   atrás de todo QLabel (o caso visível era o save_state_ vazio ao lado
   de Descartar/Salvar). As regras por tag (dots) vêm depois e continuam
   vencendo por ordem. */
QLabel { background: transparent; }
QToolTip {
    background: #26292d;
    color: #eef1f3;
    border: 1px solid #3a4046;
    border-radius: 6px;
    padding: 7px 9px;
}

/* ================================================================ sidebar */
QWidget#sidebar {
    background: #1b1e22;
    border-right: 1px solid #26292d;
}
QLabel[class="brand"] {
    font-size: 14pt;
    font-weight: 700;
    color: #eef1f3;
}
QLabel[class="brand-sub"] {
    color: #8b939b;
    font-size: 9pt;
}
QListWidget {
    background: transparent;
    border: none;
    outline: none;
}
QListWidget::item {
    background: transparent;
    border: 1px solid transparent;
    border-radius: 10px;
    padding: 8px 8px;
    margin: 2px 0px;
    color: #eef1f3;
}
QListWidget::item:selected {
    background: #26292d;
    border: 1px solid #2c556b;
}
QListWidget::item:hover:!selected { background: #21252a; }
QLabel[tag="dot-ready"] {
    background: #3ecf7a;
    border-radius: 4px;
    min-width: 8px; max-width: 8px;
    min-height: 8px; max-height: 8px;
}
QLabel[tag="dot-warn"] {
    background: #f0b429;
    border-radius: 4px;
    min-width: 8px; max-width: 8px;
    min-height: 8px; max-height: 8px;
}

/* ================================================================ cartões */
QFrame[class="card"] {
    background: #212428;
    border: 1px solid #2c3136;
    border-radius: 12px;
}
QFrame[class="mini-card"] {
    background: #1b1e22;
    border: 1px solid #2a2f34;
    border-radius: 10px;
}
QFrame[class="callout"] {
    background: #1a2f3a;
    border: 1px solid #2c556b;
    border-radius: 10px;
    padding: 9px 12px;
    color: #b9c4cc;
}
QFrame[class="groups-host"] { background: transparent; border: none; }
QFrame[class="opt"] {
    background: #1b1e22;
    border: 1px solid #2a2f34;
    border-radius: 10px;
    padding: 10px;
}
QFrame[class="field"] { background: transparent; border: none; }
/* o widget personalizado de cada item da lista é transparente para que o
   fundo de seleção/hover do QListWidget::item apareça por trás */
QWidget#itemrow { background: transparent; }
QFrame[class="engine-row"] {
    background: #1b1e22;
    border: 1px solid #2a2f34;
    border-radius: 10px;
}
QFrame[class="engine-row in-use"] { border: 1px solid #275e3c; }
QFrame[class="engine-list"] { background: transparent; border: none; }
QFrame[class="sep"] { color: #2a2f34; max-height: 1px; }

QLabel[class="section-title"] {
    font-size: 11pt;
    font-weight: 700;
    color: #eef1f3;
}
QLabel[class="hint"] {
    color: #9aa1a7;
    font-size: 9pt;
}
QLabel[class="dt"] {
    color: #7c848b;
    font-size: 9pt;
    padding-right: 14px;
}
QLabel[class="field-name"] {
    font-weight: 600;
    color: #d6dbdf;
    font-size: 10pt;
}
QLabel[class="infotip"] {
    color: #6e767c;
    font-size: 10pt;
}
QLabel[class="engine-name"] {
    font-weight: 600;
    color: #eef1f3;
    font-size: 10pt;
}
QLabel[class="engine-fam"] {
    color: #9aa1a7;
    font-weight: 700;
    font-size: 9pt;
    padding-top: 6px;
}
QLabel[class="code-head"] {
    font-family: "Noto Sans Mono", monospace;
    color: #7c848b;
    font-size: 9pt;
}
QLabel[class="model-title"] {
    font-size: 15pt;
    font-weight: 700;
    color: #eef1f3;
}
QLabel[class="model-name"] {
    font-weight: 600;
    color: #eef1f3;
}

/* ================================================================ selos */
QLabel[tag="count"] {
    background: #26292d;
    color: #9aa1a7;
    border: 1px solid #33383d;
    border-radius: 9px;
    padding: 1px 9px;
    font-size: 9pt;
}
QLabel[tag="ready"] {
    background: #1a2f22;
    color: #46d47e;
    border: 1px solid #275e3c;
    border-radius: 9px;
    padding: 1px 9px;
    font-size: 9pt;
}
QLabel[tag="warn"] {
    background: #33270e;
    color: #f0b429;
    border: 1px solid #5c4718;
    border-radius: 9px;
    padding: 1px 9px;
    font-size: 9pt;
}
QLabel[tag="custom"] {
    background: #1c3644;
    color: #3daee9;
    border: 1px solid #2c556b;
    border-radius: 9px;
    padding: 1px 9px;
    font-size: 9pt;
}

/* ================================================================ botões */
QPushButton {
    background: #292d31;
    color: #eef1f3;
    border: 1px solid #3a4046;
    border-radius: 8px;
    padding: 7px 14px;
    font-size: 10pt;
}
QPushButton:hover { background: #31363b; border-color: #464d54; }
QPushButton:pressed { background: #24282c; }
QPushButton:disabled { color: #6e767c; background: #212428; border-color: #2a2f34; }

QPushButton[class="primary"] {
    background: #3daee9;
    color: #0c1418;
    font-weight: 700;
    border: 1px solid #3daee9;
    border-radius: 8px;
    padding: 7px 16px;
}
QPushButton[class="primary"]:hover { background: #62c1f0; border-color: #62c1f0; }
QPushButton[class="primary"]:pressed { background: #2f97d1; }
QPushButton[class="primary"]:disabled {
    background: #2a2f34;
    color: #6e767c;
    border-color: #2a2f34;
}

QPushButton[class="danger"] {
    background: #382024;
    color: #e5606d;
    border: 1px solid #5e2f36;
}
QPushButton[class="danger"]:hover { background: #46262b; border-color: #74393f; }
QPushButton[class="danger"]:disabled { background: #2a2f34; color: #6e767c; }

QPushButton[class="ghost"] {
    background: transparent;
    color: #a6adb3;
    border: 1px solid #33383d;
}
QPushButton[class="ghost"]:hover { color: #eef1f3; border-color: #464d54; background: #21252a; }

QPushButton[class="linkbtn"] {
    background: transparent;
    border: none;
    color: #3daee9;
    padding: 2px 0px;
    font-size: 9.5pt;
}
QPushButton[class="linkbtn"]:hover { color: #62c1f0; text-decoration: underline; }

QPushButton[class="disclosurebtn"] {
    background: transparent;
    border: none;
    border-radius: 8px;
    color: #c6ccd2;
    padding: 6px 8px;
    font-size: 10pt;
    text-align: left;
}
QPushButton[class="disclosurebtn"]:hover { background: #26292d; }

/* ================================================================ entradas */
QLineEdit, QPlainTextEdit, QComboBox {
    background: #1a1d20;
    color: #eef1f3;
    border: 1px solid #33383d;
    border-radius: 8px;
    padding: 6px 9px;
    selection-background-color: #27455a;
}
QLineEdit:focus, QPlainTextEdit:focus, QComboBox:focus { border: 1px solid #3daee9; }
QLineEdit:disabled, QPlainTextEdit:disabled { color: #6e767c; background: #1b1e22; }
QPlainTextEdit[logbox="true"] {
    font-family: "Noto Sans Mono", monospace;
    font-size: 9pt;
    background: #141618;
    color: #9aa1a7;
    border: 1px solid #26292d;
}
QComboBox::drop-down { border: none; width: 26px; }
QComboBox::down-arrow {
    image: url({{ARROW}});
    width: 10px; height: 6px;
    margin-right: 8px;
}
QComboBox QAbstractItemView {
    background: #212428;
    color: #eef1f3;
    border: 1px solid #3a4046;
    border-radius: 8px;
    selection-background-color: #27455a;
    outline: none;
}
QCheckBox { spacing: 9px; color: #d6dbdf; font-size: 10pt; }
QCheckBox::indicator {
    width: 17px; height: 17px;
    border: 1px solid #464d54;
    border-radius: 5px;
    background: #1a1d20;
}
QCheckBox::indicator:hover { border-color: #3daee9; }
QCheckBox::indicator:checked {
    background: #3daee9;
    border: 1px solid #3daee9;
    image: url({{CHECK}});
}

/* ================================================================ abas */
QTabWidget::pane {
    border: none;
    background: transparent;
    top: 0px;
}
QTabBar { qproperty-drawBase: 0; }
QTabBar::tab {
    background: transparent;
    color: #9aa1a7;
    padding: 8px 18px;
    margin: 0px 2px;
    border: none;
    border-radius: 9px;
    font-size: 10pt;
}
QTabBar::tab:selected {
    background: #26292d;
    color: #3daee9;
    font-weight: 600;
}
QTabBar::tab:hover:!selected { background: #21252a; color: #d6dbdf; }

/* ================================================================ barras */
QScrollBar:vertical {
    background: transparent; width: 10px; margin: 2px;
}
QScrollBar::handle:vertical {
    background: #33383d; border-radius: 4px; min-height: 30px;
}
QScrollBar::handle:vertical:hover { background: #464d54; }
QScrollBar::add-line, QScrollBar::sub-line { height: 0px; width: 0px; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QScrollBar:horizontal { background: transparent; height: 10px; }
QScrollBar::handle:horizontal { background: #33383d; border-radius: 4px; min-width: 30px; }
QScrollBar::handle:horizontal:hover { background: #464d54; }

QStatusBar { background: #1b1e22; color: #9aa1a7; border-top: 1px solid #26292d; }
QStatusBar::item { border: none; }
QStatusBar QLabel { color: #9aa1a7; font-size: 9pt; }
QMenuBar { background: #1b1e22; }

/* ================================================================ diálogos */
QDialog { background: #212428; }
QMessageBox { background: #212428; }
QMenu { background: #212428; border: 1px solid #3a4046; border-radius: 8px; }
QMenu::item { padding: 6px 22px; border-radius: 6px; }
QMenu::item:selected { background: #27455a; }
)QSS";

}  // namespace app_style