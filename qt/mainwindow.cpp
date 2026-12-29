// mainwindow.cpp — a interface dedicada do StrataUI em Qt6.
#include "mainwindow.hpp"
#include "i18n.hpp"
#include "api.hpp"
#include "json_qt.hpp"

#include <QCheckBox>
#include <QApplication>
#include <QBrush>
#include <QColor>
#include <QClipboard>
#include <QCursor>
#include <QComboBox>
#include <QCompleter>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFont>
#include <QFontDatabase>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QRegularExpression>
#include <QScrollBar>
#include <QShortcut>

#include <algorithm>
#include <cctype>
#include <regex>

using namespace sjson;

// ---------------------------------------------------------------- helpers libres

namespace {

QString norm_typed(const QString& text) {
    QString t = text.trimmed().toLower();
    QString out;
    bool prev_space = false;
    for (const QChar& c : t) {
        if (c.isSpace()) {
            if (!prev_space && !out.isEmpty()) out += ' ';
            prev_space = true;
        } else {
            out += c;
            prev_space = false;
        }
    }
    return out;
}

bool typed_matches(const QString& text, const QStringList& names) {
    QString t = norm_typed(text);
    if (t.isEmpty()) return false;
    for (const QString& n : names)
        if (!n.isEmpty() && norm_typed(n) == t) return true;
    return false;
}

// motivo curto da recusa, em linguagem simples
QString blocked_why(const QString& text) {
    QString t = text;
    if (t.isEmpty()) return QString();
    if (t.contains("outro modelo")) return UI_T("a pasta dos pesos também guarda arquivos de outro modelo");
    if (t.contains("fora da sua pasta pessoal")) return UI_T("a pasta dos pesos está fora da sua pasta pessoal");
    if (t.contains("instalacao do proprio Strata")) return UI_T("a pasta faz parte da instalação do Strata");
    if (t.contains("pasta pessoal inteira")) return UI_T("a pasta apontada é a sua pasta pessoal inteira");
    return t;
}

// o nome sugerido sai da pasta, não do id interno
QString suggest_label(const QString& path, const QJsonObject& build) {
    QString p = path;
    while (p.endsWith('/') || p.endsWith('\\')) p.chop(1);
    QStringList parts = p.split(QRegularExpression("[/\\\\]"), Qt::SkipEmptyParts);
    QString base = parts.isEmpty() ? QString() : parts.takeLast();
    static QRegularExpression gguf_re(UI_T("\\.gguf$"), QRegularExpression::CaseInsensitiveOption);
    if (gguf_re.match(base).hasMatch()) {
        base = parts.isEmpty() ? base.replace(gguf_re, QString()) : parts.takeLast();
    }
    static QRegularExpression shard_re(UI_T("-\\d{5}-of-\\d{5}.*$"), QRegularExpression::CaseInsensitiveOption);
    base.replace(shard_re, QString());
    base.replace(gguf_re, QString());
    base = base.trimmed();
    if (!base.isEmpty()) return base;
    QString family = build.value("family").toString();
    QString model = build.value("model").toString().toLower();
    return family + "-" + model;
}

QJsonObject to_obj(const QJsonValue& v) {
    return v.isObject() ? v.toObject() : QJsonObject();
}

QJsonArray to_arr(const QJsonValue& v) {
    return v.isArray() ? v.toArray() : QJsonArray();
}


// JSON.stringify(x, null, 2) sem a chave fantasma
QString pretty_json(const QJsonValue& v) {
    QJsonDocument doc;
    if (v.isObject()) doc = QJsonDocument(v.toObject());
    else if (v.isArray()) doc = QJsonDocument(v.toArray());
    else {
        QJsonObject wrap;
        wrap.insert("v", v);
        doc = QJsonDocument(wrap);
    }
    QString out = QString::fromUtf8(doc.toJson(QJsonDocument::Indented));
    if (!v.isObject() && !v.isArray()) {
        // remove a chave "v": recua o bloco
        int nl = out.indexOf('\n');
        if (nl >= 0) out = out.mid(nl + 1);
        if (out.endsWith("\n}")) out.chop(2);
    }
    return out;
}

// Primeira frase de um texto de ajuda: vira a linha curta exibida abaixo do
// campo; o texto completo fica no tooltip do ⓘ. Se a primeira frase for longa
// demais (ou não houver ponto), devolve vazio — aí só o ⓘ carrega a ajuda.
QString short_help(const QString& text) {
    int dot = -1;
    for (int i = 0; i + 1 < text.size(); ++i)
        if (text.at(i) == QLatin1Char('.') && text.at(i + 1) == QLatin1Char(' ')) { dot = i; break; }
    QString first = (dot >= 0 ? text.left(dot + 1) : text).trimmed();
    if (first.isEmpty() || first.size() > 110) return QString();
    return first;
}

// Preenche uma caixa de log ao vivo com o mais recente PRIMEIRO: o texto novo
// aparece no topo e o antigo desce, assim a barra de rolagem descansa no topo
// (onde está a atividade nova) em vez de ser jogada para cima a cada poll.
// Quem estiver lendo o histórico mantém a posição — a âncora é o fim do texto,
// que é a parte antiga (estável) do conteúdo.
void setLogFeed(QPlainTextEdit* box, const QStringList& oldest_first) {
    QStringList newest_first(oldest_first);
    std::reverse(newest_first.begin(), newest_first.end());
    QScrollBar* sb = box->verticalScrollBar();
    const int prev_val = sb->value();
    const int prev_max = sb->maximum();
    box->setPlainText(newest_first.join("\n"));
    if (prev_val > 0)
        sb->setValue(std::max(0, sb->maximum() - (prev_max - prev_val)));
}

}  // namespace

// ---------------------------------------------------------------- helpers visuais

QFrame* MainWindow::card(QVBoxLayout* into, const QString& title, const QString& hint, QLabel** count) {
    auto* frame = new QFrame;
    frame->setProperty("class", "card");
    auto* v = new QVBoxLayout(frame);
    v->setContentsMargins(16, 12, 16, 14);
    v->setSpacing(8);

    // cabeçalho: título + selo opcional de estado, com fio separador fino abaixo
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* t = new QLabel(title);
    t->setProperty("class", "section-title");
    row->addWidget(t);
    row->addStretch(1);
    if (count) {
        *count = new QLabel(UI_T("—"));
        (*count)->setProperty("tag", "count");
        row->addWidget(*count);
    }
    v->addLayout(row);
    v->addWidget(hairline());
    if (!hint.isEmpty()) v->addWidget(hintLabel(hint));
    into->addWidget(frame);
    return frame;
}

QLabel* MainWindow::hintLabel(const QString& text) {
    auto* l = new QLabel(text);
    l->setProperty("class", "hint");
    l->setWordWrap(true);
    return l;
}

QLabel* MainWindow::tagLabel(const QString& cls, const QString& text) {
    auto* l = new QLabel(text);
    l->setProperty("tag", cls);
    return l;
}

// Ícone ⓘ discreto: a ajuda completa mora no tooltip, não na tela.
QLabel* MainWindow::infoTip(const QString& tip) {
    auto* l = new QLabel(UI_T("\u24d8"));
    l->setProperty("class", "infotip");
    l->setToolTip(tip);
    l->setCursor(QCursor(Qt::WhatsThisCursor));
    return l;
}

// Campo nomeado padrão do design: rótulo em negrito + ⓘ (tooltip com a ajuda
// completa) + controle + uma linha curta de apoio. Substitui os .field2 do HTML
// e os blocos .opt densos, mantendo tudo legível sem parede de texto.
QWidget* MainWindow::fieldBox(const QString& name, QWidget* control, const QString& help,
                              const QString& tip) {
    auto* w = new QFrame;
    w->setProperty("class", "field");
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(4);

    auto* row = new QHBoxLayout;
    row->setSpacing(6);
    auto* lab = new QLabel(name);
    lab->setProperty("class", "field-name");
    row->addWidget(lab);
    if (!tip.isEmpty()) row->addWidget(infoTip(tip));
    row->addStretch(1);
    v->addLayout(row);

    v->addWidget(control);
    if (!help.isEmpty()) {
        auto* h = hintLabel(help);
        if (!tip.isEmpty()) h->setToolTip(tip);
        v->addWidget(h);
    }
    return w;
}

// Linha recolhível (▸/▾) para conteúdo pesado: categorias experimental/bruto
// campos avançados e seções secundárias. O holder começa escondido.
QPushButton* MainWindow::disclosureBtn(const QString& closed, const QString& open, QWidget* holder,
                                       const QString& tip) {
    auto* b = new QPushButton(UI_T("\u25b8 ") + closed);
    b->setCheckable(true);
    b->setFlat(true);
    b->setProperty("class", "disclosurebtn");
    if (!tip.isEmpty()) b->setToolTip(tip);
    auto sync = [b, holder, closed, open](bool on) {
        b->setText(QString::fromUtf8(on ? u8"\u25be " : u8"\u25b8 ") + (on ? open : closed));
        holder->setVisible(on);
    };
    connect(b, &QPushButton::toggled, b, sync);
    holder->hide();
    return b;
}

// Fio separador fino usado nos cabeçalhos de cartão.
QFrame* MainWindow::hairline() {
    auto* f = new QFrame;
    f->setFrameShape(QFrame::HLine);
    f->setProperty("class", "sep");
    f->setFixedHeight(1);
    return f;
}

QPlainTextEdit* MainWindow::logBox(int rows) {
    auto* e = new QPlainTextEdit;
    e->setReadOnly(true);
    e->setProperty("logbox", true);
    e->setMinimumHeight(rows * 18 + 14);
    e->setMaximumHeight(rows * 18 + 60);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSizeF(mono.pointSizeF() - 0.5);
    e->setFont(mono);
    return e;
}

QLineEdit* MainWindow::numberField(const QString& placeholder, bool allow_negative) {
    auto* e = new QLineEdit;
    e->setPlaceholderText(placeholder);
    auto* v = new QRegularExpressionValidator(
        allow_negative ? QRegularExpression(UI_T("^-?[0-9]*\\.?[0-9]*$"))
                       : QRegularExpression(UI_T("^[0-9]*\\.?[0-9]*$")));
    e->setValidator(v);
    connect(e, &QLineEdit::textChanged, this, &MainWindow::markDirty);
    return e;
}

// ---------------------------------------------------------------- construção

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(UI_T("Strata — console de configuração"));
    resize(1280, 860);

    bridge_ = new Bridge(this);

    buildUi();
    statusBar()->setSizeGripEnabled(false);

    serve_timer_ = new QTimer(this);
    serve_timer_->setInterval(3000);
    connect(serve_timer_, &QTimer::timeout, this, &MainWindow::refreshServe);

    job_timer_ = new QTimer(this);
    job_timer_->setInterval(2500);
    connect(job_timer_, &QTimer::timeout, this, &MainWindow::pollJob);

    // Ctrl+R recarrega o estado (igual ao atalho da tela web)
    auto* refresh_shortcut = new QShortcut(QKeySequence("Ctrl+R"), this);
    connect(refresh_shortcut, &QShortcut::activated, this, &MainWindow::loadState);
}

void MainWindow::bootstrap() {
    loadState();
    refreshProfiles();
}

// Monta (ou remontea) a janela: o construtor chama uma vez e a troca de
// idioma chama de novo. setCentralWidget() descarta a árvore anterior.
void MainWindow::buildUi() {
    setWindowTitle(UI_T("Strata — console de configuração"));

    auto* central = new QWidget;
    auto* root = new QHBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    buildSidebar();
    root->addWidget(sidebar_);

    auto* right = new QWidget;
    auto* right_v = new QVBoxLayout(right);
    right_v->setContentsMargins(18, 14, 18, 10);
    right_v->setSpacing(10);
    buildHeader();
    right_v->addWidget(header_widget_);
    buildTabs();
    right_v->addWidget(tabs_, 1);
    root->addWidget(right, 1);

    setCentralWidget(central);
}

// Troca o idioma na hora: atualiza o dicionário, grava a escolha no settings
// global e reconstrói a UI. O formulário pendente (se houver) é reposto no
// callback do loadState(), que recarrega tudo do disco em seguida.
void MainWindow::applyLanguage() {
    if (rebuilding_) return;
    const int lang = lang_combo_ ? lang_combo_->currentIndex() : 0;
    if (lang == i18n::current()) return;
    i18n::set(lang);
    QJsonObject payload;
    payload.insert("ui_language", lang == 1 ? QStringLiteral("en") : QStringLiteral("pt"));
    bridge_->call([payload] { return api::global_save(jq::to_json(QJsonValue(payload))); },
                  [this](const QJsonValue&) {});
    pending_restore_ok_ = !current_id_.isEmpty();
    if (pending_restore_ok_) pending_restore_ = collect();
    rebuilding_ = true;
    buildUi();
    rebuilding_ = false;
    loadState();
}

// ---------------------------------------------------------------- sidebar/header/abas

void MainWindow::buildSidebar() {
    sidebar_ = new QWidget;
    sidebar_->setObjectName("sidebar");
    sidebar_->setFixedWidth(304);
    auto* v = new QVBoxLayout(sidebar_);
    v->setContentsMargins(14, 16, 10, 12);
    v->setSpacing(6);

    // bloco de marca: nome do produto + subtítulo discreto
    auto* brand = new QLabel(UI_T("Strata"));
    brand->setProperty("class", "brand");
    v->addWidget(brand);
    auto* brand_sub = new QLabel(UI_T("console de configuração"));
    brand_sub->setProperty("class", "brand-sub");
    v->addWidget(brand_sub);
    v->addWidget(hairline());

    auto* title_row = new QHBoxLayout;
    auto* title = new QLabel(UI_T("Seus modelos"));
    title->setProperty("class", "section-title");
    title_row->addWidget(title);
    title_row->addStretch(1);
    model_count_ = new QLabel(UI_T("0"));
    model_count_->setProperty("tag", "count");
    title_row->addWidget(model_count_);
    v->addLayout(title_row);

    model_list_ = new QListWidget;
    model_list_->setFrameShape(QFrame::NoFrame);
    model_list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    model_list_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    connect(model_list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        selectModel(item->data(Qt::UserRole).toString());
    });
    v->addWidget(model_list_, 1);

    btn_add_ = new QPushButton(UI_T("＋ Adicionar modelo"));
    btn_add_->setToolTip(UI_T(
        "Abre a aba para registrar pesos que já estão no disco (strata install --no-start)"));
    connect(btn_add_, &QPushButton::clicked, this, [this] { tabs_->setCurrentIndex(1); });
    v->addWidget(btn_add_);

    v->addWidget(hairline());

    btn_open_installs_ = new QPushButton(UI_T("pasta dos run configs"));
    btn_open_installs_->setProperty("class", "linkbtn");
    btn_open_installs_->setFlat(true);
    btn_open_installs_->setToolTip(UI_T(
        "Onde o Strata guarda os strata-<id>.json de cada modelo"));
    connect(btn_open_installs_, &QPushButton::clicked, this, [this] {
        QJsonArray installs = to_arr(global_.value("installs"));
        reveal(installs.isEmpty() ? QString() : installs.first().toString(), UI_T("instalações"));
    });
    v->addWidget(btn_open_installs_);

    btn_open_data_ = new QPushButton(UI_T("pasta de dados"));
    btn_open_data_->setProperty("class", "linkbtn");
    btn_open_data_->setFlat(true);
    btn_open_data_->setToolTip(UI_T(
        "Onde o Strata guarda modelos, packs e caches (data_dir)"));
    connect(btn_open_data_, &QPushButton::clicked, this, [this] {
        reveal(global_.value("data_dir").toString(), UI_T("pasta de dados"));
    });
    v->addWidget(btn_open_data_);

    strata_path_label_ = hintLabel(UI_T("procurando o comando strata…"));
    strata_path_label_->setToolTip(UI_T(
        "Executável strata encontrado no PATH — é ele quem sobe os motores"));
    v->addWidget(strata_path_label_);

    // idioma da interface: troca imediata (reconstrói a UI) e grava no settings
    // global. Os nomes dos idiomas ficam no próprio idioma (não traduzidos).
    v->addWidget(hairline());
    auto* lang_row = new QHBoxLayout;
    lang_row->setSpacing(8);
    auto* lang_label = new QLabel(UI_T("Idioma"));
    lang_label->setProperty("class", "hint");
    lang_combo_ = new QComboBox;
    lang_combo_->addItem(QStringLiteral("Português"));
    lang_combo_->addItem(QStringLiteral("English"));
    lang_combo_->setFixedWidth(150);
    lang_combo_->setToolTip(UI_T(
        "Troca o idioma da interface na hora; a escolha fica gravada no settings global."));
    lang_combo_->setCurrentIndex(i18n::current());
    connect(lang_combo_, &QComboBox::currentIndexChanged, this,
            [this](int) { applyLanguage(); });
    lang_row->addWidget(lang_label);
    lang_row->addStretch(1);
    lang_row->addWidget(lang_combo_);
    v->addLayout(lang_row);
}

void MainWindow::buildHeader() {
    header_widget_ = new QWidget;
    auto* h = new QHBoxLayout(header_widget_);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(10);

    model_title_ = new QLabel(UI_T("Nenhum modelo selecionado"));
    model_title_->setProperty("class", "model-title");
    h->addWidget(model_title_);

    model_id_label_ = new QLabel;
    model_id_label_->setProperty("class", "hint");
    model_id_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    h->addWidget(model_id_label_);

    model_flag_ = new QLabel;
    model_flag_->hide();
    h->addWidget(model_flag_);

    h->addStretch(1);

    btn_refresh_ = new QPushButton(UI_T("↻ Atualizar"));
    btn_refresh_->setProperty("class", "ghost");
    btn_refresh_->setToolTip(UI_T("Reler os configs do disco (Ctrl+R)"));
    connect(btn_refresh_, &QPushButton::clicked, this, [this] {
        loadState();
        toast(UI_T("estado atualizado"));
    });
    h->addWidget(btn_refresh_);
}

void MainWindow::buildTabs() {
    tabs_ = new QTabWidget;
    tabs_->addTab(buildSettingsView(), UI_T("Ajustes do modelo"));
    tabs_->addTab(buildAddView(), UI_T("Adicionar modelo"));
    tabs_->addTab(buildServerView(), UI_T("Servidor & acesso"));
    tabs_->addTab(buildDiagView(), UI_T("Diagnóstico"));
    tabs_->addTab(buildAboutView(), UI_T("Sobre"));
}

// ---------------------------------------------------------------- estado

void MainWindow::loadState() {
    bridge_->call([] { return api::state(); }, [this](const QJsonValue& v) {
        QJsonObject res = to_obj(v);
        if (!res.value("ok").toBool(false)) {
            QString err = res.value("error").toString();
            toast(err.isEmpty() ? UI_T("não foi possível ler o estado") : err, true);
            return;
        }
        models_ = to_arr(res.value("models"));
        global_ = to_obj(res.value("global"));
        strata_ = res.value("strata").toString();
        catalog_ = to_obj(res.value("catalog"));
        renderCatalog(catalog_);
        strata_path_label_->setText(strata_.isEmpty() ? UI_T("comando strata não encontrado") : strata_);

        bool keep = false;
        for (const QJsonValue& m : models_)
            if (m.toObject().value("id").toString() == current_id_) keep = true;
        if (!keep) current_id_ = models_.isEmpty() ? QString() : models_.first().toObject().value("id").toString();
        selectModel(current_id_);

        fillGlobal();
        engines_ = to_obj(res.value("engines"));
        renderEngines(engines_);
        removed_models_ = to_arr(res.value("removed_models"));
        renderRemovedModels(removed_models_);
        renderServe(to_obj(res.value("serve")));

        if (res.contains("job")) {
            job_ = to_obj(res.value("job"));
            job_state_->setText(jobText(job_));
            if (job_.contains("log")) {
                QJsonArray lines = to_arr(job_.value("lines"));
                QStringList out;
                for (const QJsonValue& l : lines) out << l.toString();
                if (out.isEmpty()) job_out_->setPlainText(UI_T("(sem saída ainda)"));
                else setLogFeed(job_out_, out);
            }
            btn_install_->setEnabled(!job_.value("running").toBool(false));
            if (job_.value("running").toBool(false)) pollJob();
        }
        state_loaded_ = true;
    });
}

void MainWindow::renderList() {
    model_list_->clear();
    model_count_->setText(QString::number(models_.size()));
    if (models_.isEmpty()) {
        auto* empty = new QListWidgetItem(
            UI_T("Nenhum modelo registrado.\nUse “Adicionar modelo” abaixo."));
        empty->setFlags(Qt::NoItemFlags);
        empty->setData(Qt::UserRole, QString());
        empty->setForeground(QBrush(QColor(UI_T("#9aa1a7"))));
        model_list_->addItem(empty);
        return;
    }
    for (const QJsonValue& mv : models_) {
        QJsonObject m = mv.toObject();
        QString id = m.value("id").toString();
        auto* item = new QListWidgetItem;
        item->setData(Qt::UserRole, id);

        bool ready = m.value("ready").toBool(false);
        auto* w = new QWidget;
        w->setObjectName("itemrow");   // transparente: a seleção do item aparece atrás
        auto* v = new QVBoxLayout(w);
        v->setContentsMargins(10, 7, 10, 7);
        v->setSpacing(2);

        // uma linha por modelo: ponto de estado + nome (+ selo custom quando for o caso)
        auto* top = new QHBoxLayout;
        top->setSpacing(7);
        auto* dot = new QLabel;
        dot->setProperty("tag", ready ? "dot-ready" : "dot-warn");
        dot->setFixedSize(8, 8);
        dot->setToolTip(ready ? UI_T("pronto para rodar")
                              : UI_T("faltando arquivos — veja o diagnóstico"));
        top->addWidget(dot);
        auto* name = new QLabel(m.value("display").toString());
        name->setProperty("class", "model-name");
        top->addWidget(name, 1);
        if (m.value("custom").toBool(false)) top->addWidget(tagLabel("custom", "custom"));
        v->addLayout(top);

        QString base = m.value("base").toString();
        if (base.isEmpty()) base = m.value("arch").toString();
        if (base.isEmpty()) base = id;
        double bytes = m.value("bytes").toDouble(0);
        QString ctx = m.value("settings").toObject().value("context").toVariant().toString();
        if (ctx.isEmpty()) ctx = "auto";
        auto* sub = new QLabel(base + UI_T(" · ") + jq::gb(bytes) +
                               UI_T(" · ctx ") + ctx);
        sub->setProperty("class", "hint");
        v->addWidget(sub);

        // A decoração do QSS em QListWidget::item (borda 1+1, padding 8+8 e
        // margem 2+2 = 22px de altura) é subtraída do sizeHint pelo delegate:
        // o widget do item só recebe o retângulo de conteúdo. Compensamos os
        // 22px para que o nome e a linha de apoio tenham altura legível em
        // vez de ficarem esmagados um sobre o outro.
        item->setSizeHint(QSize(276, 52 + 22));
        model_list_->addItem(item);
        model_list_->setItemWidget(item, w);
        if (id == current_id_) model_list_->setCurrentItem(item);
    }
}

sjson::Json MainWindow::model_by_id(const QJsonArray& models, const QString& id) const {
    for (const QJsonValue& mv : models) {
        QJsonObject m = mv.toObject();
        if (m.value("id").toString() == id) return jq::to_json(QJsonValue(m));
    }
    return sjson::Json();
}

sjson::Json MainWindow::current_model_json() const {
    return model_by_id(models_, current_id_);
}

void MainWindow::selectModel(const QString& id) {
    current_id_ = id;
    renderList();
    QJsonObject m;
    for (const QJsonValue& mv : models_) {
        if (mv.toObject().value("id").toString() == id) { m = mv.toObject(); break; }
    }
    if (m.isEmpty()) {
        model_title_->setText(UI_T("Nenhum modelo selecionado"));
        model_id_label_->setText(QString());
        model_flag_->hide();
        settings_body_->hide();
        cmd_line_->setPlainText(UI_T("—"));
        cmd_args_->setPlainText(UI_T("—"));
        cmd_note_->setText(QString());
        return;
    }
    model_title_->setText(m.value("display").toString());
    model_id_label_->setText(id);
    // o link da aba Servidor aponta para a porta do modelo selecionado
    int port = m.value("settings").toObject().value("port").toVariant().toInt();
    btn_engine_link_->setProperty("port", port > 0 ? port : 8080);
    bool custom = m.value("custom").toBool(false);
    model_flag_->show();
    model_flag_->setText(custom ? "custom" : UI_T("oficial"));
    model_flag_->setProperty("tag", custom ? "custom" : "ready");
    model_flag_->style()->unpolish(model_flag_);
    model_flag_->style()->polish(model_flag_);

    settings_body_->show();
    fillSettings(m);
    refreshPreview();

    // pós-troca-de-idioma: repõe o formulário pendente sobre os valores do disco
    if (pending_restore_ok_) {
        pending_restore_ok_ = false;
        QJsonObject s = pending_restore_;
        QJsonValue extra = s.take("extra");
        QJsonObject mm = m;
        mm.insert("settings", s);
        mm.insert("extra", extra);
        fillSettings(mm);
        refreshPreview();
    }

    btn_remove_->setEnabled(true);
    btn_remove_->setToolTip(UI_T(
        "Abre a caixinha: tirar da lista (os pesos ficam) ou apagar o módulo"));
    remove_note_->setText(custom
        ? UI_T("Tira da lista e guarda o run config (volta com “Restaurar”); os pesos ficam no disco.")
        : UI_T("Tira da lista e guarda o run config (volta com “Restaurar”); o Strata pode reaproveitar os pesos num novo strata launch."));
    remove_note_->setToolTip(UI_T(
        "Por padrão nada é apagado: o run config vai para “Fora da lista” e os pesos continuam no "
        "disco. Para apagar também os pesos (.gguf, .bin — dezenas de GB, sem volta), marque a "
        "caixinha dentro da confirmação e digite o id do modelo."));

    QJsonArray backups = to_arr(m.value("backups"));
    btn_reset_->setEnabled(!backups.isEmpty());
    btn_reset_->setToolTip(backups.isEmpty()
        ? UI_T("Ainda não há backup deste modelo: o que está gravado é o original")
        : UI_T("Volta o run config ao backup mais antigo (nada é apagado e o modelo continua na lista)"));
    reset_note_->setText(backups.isEmpty()
        ? UI_T("Sem backups: os valores atuais já são os originais.")
        : QString(UI_T("Backups: %1 — mais antigo: %2"))
              .arg(backups.size()).arg(backups.first().toString()));
    reset_note_->setToolTip(UI_T(
        "Restaurar copia o backup mais antigo por cima do run config atual; o estado de agora é "
        "guardado num backup novo antes de mexer."));
}

namespace {

// String(value) do JavaScript para valores de JSON
QString jval_text(const QJsonValue& v) {
    if (v.isUndefined() || v.isNull()) return QString();
    if (v.isBool()) return v.toBool() ? UI_T("true") : UI_T("false");
    if (v.isDouble()) {
        double d = v.toDouble();
        if (d == std::floor(d) && std::fabs(d) < 9.0e15)
            return QString::number(static_cast<long long>(d));
        return QString::number(d);
    }
    return v.toString();
}

void set_line(QLineEdit* e, const QJsonValue& v) { e->setText(jval_text(v)); }

void grid_clear(QGridLayout* g) {
    while (QLayoutItem* it = g->takeAt(0)) {
        if (QWidget* w = it->widget()) w->deleteLater();
        delete it;
    }
}

QString opt_value(QWidget* w) {
    if (auto* ck = qobject_cast<QCheckBox*>(w)) return ck->isChecked() ? "true" : "false";
    if (auto* cb = qobject_cast<QComboBox*>(w))
        return cb->currentIndex() <= 0 ? QString() : cb->currentText();
    if (auto* te = qobject_cast<QPlainTextEdit*>(w)) return te->toPlainText();
    if (auto* e = qobject_cast<QLineEdit*>(w)) return e->text();
    return QString();
}

void opt_set_value(QWidget* w, const QString& v) {
    if (auto* ck = qobject_cast<QCheckBox*>(w)) { ck->setChecked(v == "true"); return; }
    if (auto* cb = qobject_cast<QComboBox*>(w)) {
        int idx = v.isEmpty() ? 0 : cb->findText(v);
        cb->setCurrentIndex(idx >= 0 ? idx : 0);
        return;
    }
    if (auto* te = qobject_cast<QPlainTextEdit*>(w)) { te->setPlainText(v); return; }
    if (auto* e = qobject_cast<QLineEdit*>(w)) e->setText(v);
}

void set_mtp_combo(QComboBox* cb, const QJsonValue& v) {
    QString s = jval_text(v);
    int idx = cb->findData(s);
    cb->setCurrentIndex(idx >= 0 ? idx : -1);   // valor fora da lista = nada selecionado (igual ao <select>)

}
}  // namespace

// ---------------------------------------------------------------- ajustes do modelo

void MainWindow::fillSettings(const QJsonObject& m) {
    bool custom = m.value("custom").toBool(false);
    id_tag_->setText(custom ? UI_T("custom") : UI_T("oficial"));
    id_tag_->setProperty("tag", custom ? "custom" : "ready");
    id_tag_->style()->unpolish(id_tag_);
    id_tag_->style()->polish(id_tag_);

    QJsonObject s = m.value("settings").toObject();
    QJsonObject files = m.value("files").toObject();

    grid_clear(info_grid_);
    int r = 0;
    auto add_row = [&](const QString& k, const QString& v) {
        auto* dt = new QLabel(k);
        dt->setProperty("class", "dt");
        auto* dd = new QLabel(v.isEmpty() ? "—" : v);
        dd->setTextInteractionFlags(Qt::TextSelectableByMouse);
        dd->setWordWrap(true);
        info_grid_->addWidget(dt, r, 0);
        info_grid_->addWidget(dd, r, 1);
        ++r;
    };
    QString arch;
    {
        QStringList parts;
        QString a = m.value("arch").toString();
        QString b = m.value("backend").toString();
        if (!a.isEmpty()) parts << a;
        if (!b.isEmpty()) parts << b;
        arch = parts.join(" · ");
    }
    QString shards;
    {
        QJsonArray sh = to_arr(files.value("shards"));
        shards = sh.isEmpty() ? "0" : QString::number(sh.size());
    }
    add_row(UI_T("id do config"), m.value("id").toString());
    add_row(UI_T("alias interno"), m.value("alias").toString());
    add_row(UI_T("família / base"), m.value("base").toString());
    add_row(UI_T("arquitetura"), arch);
    add_row(UI_T("tamanho"), jq::gb(m.value("bytes").toDouble(0)));
    add_row(UI_T("estado"), m.value("ready").toBool(false) ? UI_T("pronto para servir") : UI_T("faltando arquivos"));
    add_row("pack", files.value("pack").toString());
    add_row("tokenizer", files.value("tokenizer").toString());
    add_row("shards", shards);
    add_row(UI_T("origem (custom)"), m.value("custom_source").toString());
    add_row("config", m.value("path").toString());
    add_row("log", s.value("log").toString());

    set_line(le_context_, s.value("context"));
    set_mtp_combo(cb_mtp_, s.value("mtp"));
    set_line(le_mtp_spec_, s.value("mtp_spec"));
    set_line(le_kv_, s.value("kv"));
    set_line(le_kv_resident_, s.value("kv_resident"));
    set_line(le_vram_, s.value("vram_reserve"));
    set_line(le_prefill_, s.value("prefill"));
    set_line(le_parallel_, s.value("parallel"));
    set_line(le_port_, s.value("port"));
    ck_vision_->setChecked(s.value("vision").toBool(false));
    set_line(le_drafting_, s.value("drafting"));
    set_line(le_effort_, s.value("effort"));
    set_line(le_thinking_, s.value("thinking"));
    set_line(le_spec_, s.value("spec"));

    fillExtra(m.value("extra").toObject());
    // estado de gravação: só zera quando o modelo preenchido muda (ou quando o
    // loadState() não é o pós-save). Assim "salvo · backup: X" sobrevive ao
    // loadState() que o saveModel dispara, e "alterações não salvas" some ao
    // descartar ou recarregar.
    const QString m_id = m.value("id").toString();
    if (m_id != fill_id_ || !keep_save_message_) {
        fill_id_ = m_id;
        save_state_->setText(current_id_.isEmpty()
                                 ? QString()
                                 : UI_T("sem alterações"));
    }
    keep_save_message_ = false;
}

void MainWindow::fillExtra(const QJsonObject& extra) {
    for (auto it = opt_widgets_.constBegin(); it != opt_widgets_.constEnd(); ++it) {
        const QJsonValue v = extra.value(it.key());
        opt_set_value(it.value(), jval_text(v));
        opt_initial_.insert(it.key(), opt_value(it.value()));
    }
}

QJsonObject MainWindow::collectExtra() const {
    QJsonObject out;
    for (auto it = opt_widgets_.constBegin(); it != opt_widgets_.constEnd(); ++it) {
        QString valor = opt_value(it.value());
        QString inicial = opt_initial_.value(it.key());
        if (valor != inicial) {
            if (qobject_cast<QCheckBox*>(it.value()))
                out.insert(it.key(), valor == "true");
            else
                out.insert(it.key(), valor);
        }
    }
    return out;
}

QJsonObject MainWindow::collect() const {
    QJsonObject out;
    out.insert("context", le_context_->text().trimmed());
    out.insert("mtp", cb_mtp_->currentIndex() < 0 ? QString() : cb_mtp_->currentData().toString());
    out.insert("mtp_spec", le_mtp_spec_->text().trimmed());
    QString kv = le_kv_->text().trimmed();
    out.insert("kv", kv.isEmpty() ? "auto" : kv);
    out.insert("kv_resident", le_kv_resident_->text().trimmed());
    out.insert("prefill", le_prefill_->text().trimmed());
    out.insert("parallel", le_parallel_->text().trimmed());
    out.insert("vram_reserve", le_vram_->text().trimmed());
    out.insert("port", le_port_->text().trimmed());
    out.insert("vision", ck_vision_->isChecked());
    out.insert("drafting", le_drafting_->text().trimmed());
    out.insert("thinking", le_thinking_->text().trimmed());
    out.insert("effort", le_effort_->text().trimmed());
    out.insert("spec", le_spec_->text().trimmed());
    out.insert("extra", collectExtra());
    return out;
}

void MainWindow::applyPatch(const QJsonObject& patch) {
    set_line(le_context_, patch.value("context"));
    set_mtp_combo(cb_mtp_, patch.value("mtp"));
    set_line(le_mtp_spec_, patch.value("mtp_spec"));
    set_line(le_kv_, patch.value("kv"));
    set_line(le_kv_resident_, patch.value("kv_resident"));
    set_line(le_vram_, patch.value("vram_reserve"));
    set_line(le_prefill_, patch.value("prefill"));
    set_line(le_parallel_, patch.value("parallel"));
    set_line(le_port_, patch.value("port"));
    QJsonValue vision = patch.value("vision");
    ck_vision_->setChecked(vision.isBool() && vision.toBool());
    set_line(le_drafting_, patch.value("drafting"));
    set_line(le_effort_, patch.value("effort"));
    set_line(le_thinking_, patch.value("thinking"));
    set_line(le_spec_, patch.value("spec"));
    fillExtra(patch.value("extra").toObject());
}

QWidget* MainWindow::buildOptionWidget(const QJsonObject& spec, const QString& cat_id) {
    Q_UNUSED(cat_id);
    QString key = spec.value("key").toString();
    QString kind = spec.value("kind").toString();
    QString type = spec.value("type").toString();
    QString label = spec.value("label").toString();
    QString help = spec.value("help").toString();
    QJsonArray flags = to_arr(spec.value("flags"));
    bool is_bool = kind == "arg-bool" || type == "bool";

    // --- controle desta opção (mesma lógica do catálogo web) ---
    QWidget* control = nullptr;
    if (is_bool) {
        auto* ck = new QCheckBox;
        connect(ck, &QCheckBox::toggled, this, &MainWindow::markDirty);
        control = ck;
    } else if (kind == "raw-args" || kind == "raw-env") {
        auto* te = new QPlainTextEdit;
        te->setPlaceholderText(UI_T("vazio = padrão"));
        te->setFixedHeight(52);
        connect(te, &QPlainTextEdit::textChanged, this, &MainWindow::markDirty);
        control = te;
    } else if (spec.contains("choices")) {
        auto* cb = new QComboBox;
        cb->addItem(UI_T("vazio = padrão"));
        for (const QJsonValue& c : to_arr(spec.value("choices"))) cb->addItem(c.toString());
        cb->setCurrentIndex(0);
        connect(cb, &QComboBox::currentIndexChanged, this, &MainWindow::markDirty);
        control = cb;
    } else {
        auto* e = new QLineEdit;
        e->setPlaceholderText(UI_T("vazio = padrão"));
        if (type == "int" || type == "num") {
            QValidator* v = type == "int" ? static_cast<QValidator*>(new QIntValidator)
                                          : static_cast<QValidator*>(new QDoubleValidator);
            if (spec.contains("min") && spec.contains("max")) {
                if (type == "int")
                    static_cast<QIntValidator*>(v)->setRange(spec.value("min").toVariant().toInt(),
                                                             spec.value("max").toVariant().toInt());
                else
                    static_cast<QDoubleValidator*>(v)->setRange(spec.value("min").toDouble(),
                                                                spec.value("max").toDouble());
            } else if (spec.contains("min")) {
                if (type == "int")
                    static_cast<QIntValidator*>(v)->setBottom(spec.value("min").toVariant().toInt());
                else
                    static_cast<QDoubleValidator*>(v)->setBottom(spec.value("min").toDouble());
            } else if (spec.contains("max")) {
                if (type == "int")
                    static_cast<QIntValidator*>(v)->setTop(spec.value("max").toVariant().toInt());
                else
                    static_cast<QDoubleValidator*>(v)->setTop(spec.value("max").toDouble());
            }
            e->setValidator(v);
        }
        connect(e, &QLineEdit::textChanged, this, &MainWindow::markDirty);
        control = e;
    }

    // --- bloco limpo: nome (ou checkbox rotulado) + ⓘ + controle + ajuda curta ---
    auto* block = new QFrame;
    block->setProperty("class", "opt");
    auto* bv = new QVBoxLayout(block);
    bv->setContentsMargins(0, 0, 0, 0);
    bv->setSpacing(5);

    auto* row = new QHBoxLayout;
    row->setSpacing(6);
    if (is_bool) {
        auto* ck = qobject_cast<QCheckBox*>(control);
        ck->setText(label);
        row->addWidget(ck);
    } else {
        auto* lab = new QLabel(label);
        lab->setProperty("class", "field-name");
        row->addWidget(lab);
    }
    // a flag só aparece quando difere do nome exibido (na maioria dos casos o
    // label do catálogo já É a primeira flag — repeti-la era poluição visual)
    if (!flags.isEmpty() && flags.first().toString() != label) {
        auto* fl = new QLabel(flags.first().toString());
        fl->setProperty("class", "code-head");
        row->addWidget(fl);
    }
    row->addStretch(1);
    if (!help.isEmpty()) row->addWidget(infoTip(help));
    bv->addLayout(row);

    if (!is_bool) bv->addWidget(control);

    // a primeira frase do help vira a linha curta; o texto completo fica no tooltip
    QString short_h = short_help(help);
    if (!short_h.isEmpty()) {
        auto* h = hintLabel(short_h);
        h->setToolTip(help);
        bv->addWidget(h);
    }

    opt_widgets_.insert(key, control);
    opt_initial_.insert(key, QString());
    return block;
}

void MainWindow::renderCatalog(const QJsonObject& catalog) {
    while (QLayoutItem* it = groups_layout_->takeAt(0)) {
        if (QWidget* w = it->widget()) w->deleteLater();
        delete it;
    }
    opt_widgets_.clear();
    opt_initial_.clear();

    QJsonArray opts = to_arr(catalog.value("options"));
    for (const QJsonValue& cv : to_arr(catalog.value("categories"))) {
        QJsonObject cat = cv.toObject();
        QString id = cat.value("id").toString();
        QVector<QJsonObject> items;
        for (const QJsonValue& ov : opts) {
            QJsonObject o = ov.toObject();
            if (o.value("cat").toString() == id) items.append(o);
        }
        if (items.isEmpty()) continue;

        // um cartão por categoria: título + selo com a contagem + intro como apoio
        QLabel* count = nullptr;
        QFrame* cat_card = card(groups_layout_, cat.value("title").toString(),
                                cat.value("intro").toString(), &count);
        count->setText(QString::number(items.size()));
        QVBoxLayout* cv_layout = static_cast<QVBoxLayout*>(cat_card->layout());

        auto* grid = new QGridLayout;
        grid->setSpacing(14);
        grid->setColumnStretch(0, 1);
        grid->setColumnStretch(1, 1);
        int r = 0, c = 0;
        for (const QJsonObject& spec : items) {
            QWidget* w = buildOptionWidget(spec, id);
            grid->addWidget(w, r, c);
            if (++c >= 2) { c = 0; ++r; }
        }

        // categorias pesadas (experimental/bruto) ficam atrás de uma linha ▸
        bool heavy = id == "experimental" || id == "bruto";
        auto* holder = new QWidget;
        holder->setLayout(grid);
        if (heavy) {
            QString n = QString::number(items.size());
            cv_layout->addWidget(disclosureBtn(
                UI_T("Mostrar as %1 opções desta categoria").arg(n),
                UI_T("Ocultar as %1 opções desta categoria").arg(n), holder));
            cv_layout->addWidget(holder);
        } else {
            cv_layout->addWidget(holder);
        }
    }
}

void MainWindow::markDirty() {
    if (!current_id_.isEmpty()) save_state_->setText(UI_T("alterações não salvas"));
}

void MainWindow::refreshPreview() {
    if (current_id_.isEmpty()) {
        cmd_line_->setPlainText(UI_T("—"));
        cmd_args_->setPlainText(UI_T("—"));
        cmd_note_->setText(QString());
        return;
    }
    QString id = current_id_;
    QJsonObject settings = collect();
    bridge_->call(
        [id, settings] { return api::preview(id.toStdString(), jq::to_json(QJsonValue(settings))); },
        [this](const QJsonValue& v) {
            QJsonObject res = to_obj(v);
            if (!res.value("ok").toBool(false)) {
                QString err = res.value("error").toString();
                cmd_note_->setText(err.isEmpty() ? UI_T("prévia indisponível") : err);
                return;
            }
            cmd_line_->setPlainText(res.value("command").toString());
            QString args = res.value("args_line").toString();
            cmd_args_->setPlainText(args.isEmpty() ? UI_T("(sem argumentos gravados)") : args);
            cmd_note_->setText(UI_T("porta %1 · %2")
                                   .arg(jval_text(res.value("port")))
                                   .arg(res.value("cwd").toString()));
        });
}

void MainWindow::saveModel() {
    if (current_id_.isEmpty()) return;
    QString id = current_id_;
    QJsonObject settings = collect();
    btn_save_->setEnabled(false);
    bridge_->call(
        [id, settings] { return api::save(id.toStdString(), jq::to_json(QJsonValue(settings))); },
        [this](const QJsonValue& v) {
            QJsonObject res = to_obj(v);
            btn_save_->setEnabled(true);
            if (!res.value("ok").toBool(false)) {
                QString err = res.value("error").toString();
                toast(err.isEmpty() ? UI_T("falha ao salvar") : err, true);
                return;
            }
            QString backup_path = res.value("backup").toString();
            QString base = backup_path.section('/', -1);
            save_state_->setText(UI_T("salvo · backup: %1").arg(base.isEmpty() ? "—" : base));
            toast(UI_T("Ajustes gravados no run config"));
            keep_save_message_ = true;
            loadState();
        });
}

void MainWindow::clearFields() {
    if (current_id_.isEmpty()) return;
    QJsonObject patch;
    patch.insert("mtp", "auto");
    applyPatch(patch);
    toast(UI_T("campos limpos: vazio = padrão do Strata (nada foi gravado)"));
    refreshPreview();
}

// ---------------------------------------------------------------- servidor do modelo

void MainWindow::renderServe(const QJsonObject& serve) {
    serve_ = serve;
    bool running = serve.value("running").toBool(false);
    bool ready = serve.value("ready").toBool(false);
    QString state = serve.value("state").toString();
    // o estado chega da camada de domínio em pt ("no ar", "carregando",
    // "parou (codigo N)"); a tradução acontece só na exibição.
    if (state.startsWith(QLatin1String("parou (codigo ")))
        state = UI_T("parou (código ")
                + state.mid(QStringLiteral("parou (codigo ").size());
    else
        state = i18n::tr(state);

    serve_state_->setText(state.isEmpty() ? (running ? UI_T("carregando") : UI_T("parado")) : state);
    serve_state_->setProperty("tag", ready ? "ready" : "count");
    serve_state_->style()->unpolish(serve_state_);
    serve_state_->style()->polish(serve_state_);

    btn_serve_load_->setEnabled(!running);
    btn_serve_stop_->setEnabled(running);

    int port = serve.value("port").toVariant().toInt();
    btn_serve_open_->setVisible(ready);
    if (port > 0) {
        btn_serve_open_->setText(UI_T("abrir o chat (%1)").arg(port));
        btn_serve_open_->setProperty("port", port);
    }

    QStringList note;
    if (ready) note << UI_T("no ar em http://127.0.0.1:%1/").arg(port);
    else if (running) note << UI_T("carregando na placa e na RAM (a primeira vez demora: são dezenas de GB)");
    else if (state.startsWith("parou")) note << state;
    serve_note_->setText(note.join(" · "));

    QJsonArray lines = to_arr(serve.value("lines"));
    QStringList tail;
    for (qsizetype i = std::max<qsizetype>(0, lines.size() - 40); i < lines.size(); ++i) tail << lines[i].toString();
    serve_log_->setVisible(!tail.isEmpty());
    if (!tail.isEmpty()) setLogFeed(serve_log_, tail);

    // só religa o timer com a janela visível; resumePolling() cuida da volta
    if (running && !serve_timer_->isActive() && isVisible()) serve_timer_->start();
    if (!running && serve_timer_->isActive()) serve_timer_->stop();
}

void MainWindow::refreshServe() {
    bridge_->call([] { return api::serve(); }, [this](const QJsonValue& v) {
        QJsonObject res = to_obj(v);
        // renderiza enquanto ok não for false; para de pollar no erro
        if (!res.contains("ok") || res.value("ok").toBool(false)) {
            renderServe(res);
        } else if (serve_timer_->isActive()) {
            serve_timer_->stop();
        }
    });
}

void MainWindow::loadModel() {
    if (current_id_.isEmpty()) { toast(UI_T("escolha um modelo na lista"), true); return; }
    QString id = current_id_;
    btn_serve_load_->setEnabled(false);
    serve_note_->setText(UI_T("iniciando…"));
    profile_out_->hide();
    bridge_->call([id] { return api::serve_load(id.toStdString()); },
                  [this](const QJsonValue& v) {
                      QJsonObject res = to_obj(v);
                      if (!res.value("ok").toBool(false)) {
                          QString err = res.value("error").toString();
                          serve_note_->setText(err.isEmpty() ? UI_T("não foi possível carregar") : err);
                          toast(err.isEmpty() ? UI_T("não foi possível carregar o modelo") : err, true);
                          btn_serve_load_->setEnabled(serve_.value("running").toBool(false) ? false : true);
                          return;
                      }
                      if (res.value("already").toBool(false)) toast(UI_T("este modelo já estava carregado"));
                      else toast(UI_T("motor subindo: acompanhe o estado e o log abaixo"));
                      renderServe(res);
                      refreshServe();
                      btn_serve_load_->setEnabled(serve_.value("running").toBool(false));
                  });
}

void MainWindow::stopModel() {
    btn_serve_stop_->setEnabled(false);
    serve_note_->setText(UI_T("encerrando o motor e liberando a placa…"));
    bridge_->call([] { return api::serve_stop(); }, [this](const QJsonValue& v) {
        QJsonObject res = to_obj(v);
        bool ok = res.value("ok").toBool(false);
        QString note = res.value("note").toString();
        if (note.isEmpty()) note = res.value("error").toString();
        if (note.isEmpty()) note = ok ? UI_T("motor encerrado") : UI_T("o motor não terminou");
        toast(note, !ok);
        loadState();
    });
}

void MainWindow::makeProfile() {
    if (current_id_.isEmpty()) { toast(UI_T("escolha um modelo na lista"), true); return; }
    QString id = current_id_;
    term_profile_note_->setText(UI_T("gravando o perfil…"));
    profile_out_->hide();
    bridge_->call([id] { return api::model_terminal_profile(id.toStdString()); },
                  [this](const QJsonValue& v) {
                      QJsonObject res = to_obj(v);
                      if (!res.value("ok").toBool(false)) {
                          QString err = res.value("error").toString();
                          term_profile_note_->setText(err.isEmpty() ? UI_T("não foi possível salvar o perfil") : err);
                          toast(err.isEmpty() ? UI_T("não foi possível salvar o perfil") : err, true);
                          return;
                      }
                      QString profile = res.value("profile").toString();
                      term_profile_note_->setText(UI_T("perfil \"%1\" gravado").arg(profile));
                      QJsonObject cmds = res.value("commands").toObject();
                      QStringList lines;
                      for (const char* k : {"start", "status", "stop"}) {
                          QString c = cmds.value(k).toString();
                          if (!c.isEmpty()) lines << "  " + c;
                      }
                      profile_out_->show();
                      profile_out_->setPlainText(
                          UI_T("no terminal, com o perfil salvo:\n") + lines.join("\n") +
                          UI_T("\n\n(o servidor do modelo continua: %1)").arg(profile));
                      toast(UI_T("perfil salvo: agora o modelo também sobe pelo terminal"));
                  });
}

// ---------------------------------------------------------------- perfis desta tela

void MainWindow::refreshProfiles() {
    bridge_->call([] { return api::profiles(); }, [this](const QJsonValue& v) {
        QJsonObject res = to_obj(v);
        QString keep = profile_combo_->currentText();
        profile_combo_->clear();
        QJsonArray rows = to_arr(res.value("profiles"));
        if (rows.isEmpty()) {
            profile_combo_->addItem(UI_T("(nenhum perfil salvo)"));
            profile_combo_->setItemData(0, QString());
            return;
        }
        for (const QJsonValue& rv : rows) {
            QJsonObject row = rv.toObject();
            QString name = row.value("name").toString();
            int keys = row.value("keys").toVariant().toInt();
            QString saved_at = row.value("saved_at").toString();
            QString text = UI_T("%1 · %2 %3").arg(name).arg(keys).arg(keys == 1 ? "ajuste" : "ajustes");
            if (!saved_at.isEmpty()) text += " · " + saved_at;
            profile_combo_->addItem(text);
            profile_combo_->setItemData(profile_combo_->count() - 1, name);
        }
        if (!keep.isEmpty()) {
            int idx = profile_combo_->findText(keep);
            if (idx >= 0) profile_combo_->setCurrentIndex(idx);
        }
    });
}

void MainWindow::saveProfile() {
    if (current_id_.isEmpty()) { toast(UI_T("escolha um modelo primeiro"), true); return; }
    QString name = profile_name_->text().trimmed();
    if (name.isEmpty()) { toast(UI_T("dê um nome ao perfil"), true); return; }
    QString id = current_id_;
    QJsonObject settings = collect();
    bridge_->call(
        [name, id, settings] {
            return api::profile_save(name.toStdString(), id.toStdString(),
                                     jq::to_json(QJsonValue(settings)));
        },
        [this](const QJsonValue& v) {
            QJsonObject res = to_obj(v);
            if (!res.value("ok").toBool(false)) {
                QString err = res.value("error").toString();
                toast(err.isEmpty() ? UI_T("não foi possível salvar o perfil") : err, true);
                return;
            }
            profile_name_->clear();
            profile_note_->setText(UI_T("perfil \"%1\" salvo — carregue-o em qualquer modelo")
                                       .arg(res.value("name").toString()));
            refreshProfiles();
            toast(UI_T("perfil salvo"));
        });
}

void MainWindow::loadProfileFromList() {
    QString name = profile_combo_->currentData().toString();
    if (name.isEmpty()) { toast(UI_T("nenhum perfil salvo ainda"), true); return; }
    bridge_->call([name] { return api::profile_load(name.toStdString()); },
                  [this, name](const QJsonValue& v) {
                      QJsonObject res = to_obj(v);
                      if (!res.value("ok").toBool(false)) {
                          QString err = res.value("error").toString();
                          toast(err.isEmpty() ? UI_T("não foi possível carregar o perfil") : err, true);
                          return;
                      }
                      applyPatch(res.value("settings").toObject());
                      profile_note_->setText(UI_T("perfil \"%1\" carregado no formulário — ainda não gravado")
                                                 .arg(res.value("name").toString()));
                      toast(UI_T("perfil carregado; clique em Salvar para gravar no modelo"));
                      refreshPreview();
                  });
}

void MainWindow::deleteProfile() {
    QString name = profile_combo_->currentData().toString();
    if (name.isEmpty()) { toast(UI_T("nenhum perfil para apagar"), true); return; }
    bridge_->call([name] { return api::profile_delete(name.toStdString()); },
                  [this, name](const QJsonValue& v) {
                      QJsonObject res = to_obj(v);
                      if (!res.value("ok").toBool(false)) {
                          QString err = res.value("error").toString();
                          toast(err.isEmpty() ? UI_T("não foi possível apagar o perfil") : err, true);
                          return;
                      }
                      profile_note_->setText(UI_T("perfil \"%1\" apagado").arg(res.value("name").toString()));
                      refreshProfiles();
                      toast(UI_T("perfil apagado"));
                  });
}

// ---------------------------------------------------------------- manutenção

void MainWindow::destructiveRestore() {
    QJsonObject m;
    for (const QJsonValue& mv : models_) {
        if (mv.toObject().value("id").toString() == current_id_) { m = mv.toObject(); break; }
    }
    if (m.isEmpty()) return;
    QJsonArray backups = to_arr(m.value("backups"));
    if (backups.isEmpty()) {
        toast(UI_T("Ainda não há backup deste run config: o que está gravado é o original."), true);
        return;
    }
    QString display = m.value("display").toString();
    QMessageBox::StandardButton ans = QMessageBox::question(
        this, UI_T("Restaurar ajustes"),
        UI_T("Restaurar os ajustes de \"%1\"?\n\n"
                "O run config volta ao conteúdo de %2, o backup mais antigo — o estado de antes das "
                "alterações feitas nesta tela. O estado atual é guardado num backup novo e os pesos "
                "não mudam.")
            .arg(display, backups.first().toString()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (ans != QMessageBox::Yes) return;
    QString id = current_id_;
    bridge_->call([id] { return api::model_reset(id.toStdString(), false); },
                  [this](const QJsonValue& v) {
                      QJsonObject res = to_obj(v);
                      if (res.contains("ok") && !res.value("ok").toBool(false)) {
                          QString err = res.value("error").toString();
                          if (err.isEmpty()) err = res.value("text").toString();
                          toast(err.isEmpty() ? UI_T("o Strata recusou a operação") : err, true);
                      } else {
                          QString note = res.value("note").toString();
                          toast(note.isEmpty() ? UI_T("Ajustes restaurados do backup") : note);
                      }
                      loadState();
                  });
}

void MainWindow::destructiveDeep() {
    QJsonObject m;
    for (const QJsonValue& mv : models_) {
        if (mv.toObject().value("id").toString() == current_id_) { m = mv.toObject(); break; }
    }
    if (m.isEmpty()) return;
    QMessageBox::StandardButton ans = QMessageBox::question(
        this, UI_T("Reset profundo"),
        UI_T("Reset profundo de \"%1\"?\n\n"
                "O Strata vai APAGAR o run config (guardando um .reset-<data>.bak) e o modelo sai da "
                "lista até ser preparado de novo por strata launch. Os pesos em disco continuam lá — "
                "apagar os pesos é só na caixinha de remoção. Prefira “Restaurar ajustes”.")
            .arg(m.value("display").toString()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (ans != QMessageBox::Yes) return;
    QString id = current_id_;
    bridge_->call([id] { return api::model_reset(id.toStdString(), true); },
                  [this](const QJsonValue& v) {
                      QJsonObject res = to_obj(v);
                      if (res.contains("ok") && !res.value("ok").toBool(false)) {
                          QString err = res.value("error").toString();
                          if (err.isEmpty()) err = res.value("text").toString();
                          toast(err.isEmpty() ? UI_T("o Strata recusou a operação") : err, true);
                      } else {
                          QString note = res.value("note").toString();
                          toast(note.isEmpty() ? UI_T("Reset profundo aplicado") : note);
                      }
                      loadState();
                  });
}

void MainWindow::openModelDialog(const QJsonObject& m) {
    model_pending_ = m;
    QJsonObject w = m.value("weights").toObject();
    QJsonArray dirs = to_arr(w.value("dirs"));
    QString blocked = w.value("blocked").toString();
    bool can_delete = w.value("deletable").toBool(false) && blocked.isEmpty();

    QDialog dlg(this);
    auto* v = new QVBoxLayout(&dlg);
    auto* title = new QLabel(UI_T("Remover %1 da lista").arg(m.value("display").toString()));
    title->setProperty("class", "section-title");
    v->addWidget(title);

    QStringList info_parts;
    QString id = m.value("id").toString();
    if (!id.isEmpty()) info_parts << id;
    info_parts << (m.value("custom").toBool(false) ? UI_T("build custom") : UI_T("padrão do projeto"));
    QString base = m.value("base").toString();
    if (!base.isEmpty()) info_parts << base;
    info_parts << jq::gb(m.value("bytes").toDouble(0));
    info_parts << (m.value("ready").toBool(false) ? UI_T("pronto para rodar") : UI_T("incompleto"));
    v->addWidget(hintLabel(info_parts.join(" · ")));

    auto* paths = new QLabel(dirs.isEmpty()
        ? UI_T("pesos: não encontrei agora as pastas deste modelo no disco")
        : UI_T("pesos: ") + [&] {
              QStringList d;
              for (const QJsonValue& x : dirs) d << x.toString();
              return d.join("  ·  ");
          }());
    paths->setWordWrap(true);
    paths->setProperty("class", "hint");
    v->addWidget(paths);

    auto* del = new QCheckBox(UI_T("apagar o módulo — apagar os pesos do disco"));
    del->setChecked(false);
    del->setEnabled(can_delete);
    del->setToolTip(can_delete ? QString()
                               : (blocked.isEmpty() ? UI_T("não há pastas de pesos para apagar") : blocked_why(blocked)));
    v->addWidget(del);

    auto* warn = hintLabel(QString());
    warn->setWordWrap(true);
    v->addWidget(warn);

    auto* typed_row = new QHBoxLayout;
    typed_row->addWidget(new QLabel(UI_T("digite o id do modelo para confirmar a exclusão dos pesos")));
    auto* typed = new QLineEdit;
    typed->setPlaceholderText(id);
    typed_row->addWidget(typed, 1);
    auto* typed_wrap_widget = new QWidget;
    typed_wrap_widget->setLayout(typed_row);
    typed_wrap_widget->hide();
    v->addWidget(typed_wrap_widget);
    v->addWidget(hintLabel(UI_T("Não tem volta: para usar de novo é preciso reimportar os arquivos.")));

    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* cancel = new QPushButton(UI_T("Cancelar"));
    auto* ok = new QPushButton(UI_T("Remover da lista"));
    ok->setDefault(true);
    buttons->addWidget(cancel);
    buttons->addWidget(ok);
    v->addLayout(buttons);

    auto sync = [&]() {
        bool del_on = del->isChecked() && del->isEnabled();
        typed_wrap_widget->setVisible(del_on);
        ok->setText(del_on ? UI_T("Apagar o módulo") : UI_T("Remover da lista"));
        ok->setProperty("class", del_on ? "danger" : "primary");
        ok->style()->unpolish(ok);
        ok->style()->polish(ok);
        bool gate = !del_on || typed_matches(typed->text(), {id, m.value("display").toString()});
        ok->setEnabled(gate);
        if (del_on) {
            QStringList dir_names;
            for (const QJsonValue& x : dirs) dir_names << x.toString();
            warn->setText(blocked.isEmpty()
                ? UI_T("Vai APAGAR %1 de pesos em %2 pasta(s), sem volta: para usar de novo é preciso "
                          "reimportar os arquivos. O run config fica em “Fora da lista” (volta com "
                          "Restaurar); o pack compartilhado com outros modelos e a pasta de origem do "
                          "import não são tocados. Para confirmar, digite %3 na caixa abaixo — o botão "
                          "só libera com o texto certo.")
                      .arg(jq::gb(m.value("bytes").toDouble(0)))
                      .arg(dir_names.size())
                      .arg(id)
                : UI_T("Não dá para apagar os pesos deste modelo: %1. Desmarque a caixinha para só "
                          "tirar da lista.")
                      .arg(blocked_why(blocked)));
        } else {
            QString extra_custom = m.value("custom").toBool(false)
                ? QString()
                : UI_T(" É um padrão do projeto: o Strata pode prepará-lo de novo com strata launch, "
                  "reaproveitando estes mesmos arquivos.");
            QString extra_blocked = blocked.isEmpty() ? QString()
                : UI_T(" A caixinha “apagar o módulo” fica indisponível: %1.").arg(blocked_why(blocked));
            warn->setText(
                UI_T("Só sai da lista: o run config vai para “Fora da lista” (volta com “Restaurar”, "
                     "logo abaixo) e os pesos (%1) continuam no disco, prontos para reimportar a "
                     "qualquer momento.")
                    .arg(jq::gb(m.value("bytes").toDouble(0))) +
                extra_custom + extra_blocked);
        }
    };
    connect(del, &QCheckBox::toggled, this, [&](bool) { sync(); });
    connect(typed, &QLineEdit::textChanged, this, [&](const QString&) { sync(); });
    connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
    sync();

    if (dlg.exec() != QDialog::Accepted) return;
    confirmModelRemove(del->isChecked() && del->isEnabled(), typed->text().trimmed());
}

void MainWindow::restoreModel(const QString& id) {
    bridge_->call([id] { return api::model_restore(id.toStdString()); }, [this, id](const QJsonValue& v) {
        QJsonObject res = to_obj(v);
        if (res.contains("ok") && !res.value("ok").toBool(false)) {
            QString err = res.value("error").toString();
            toast(err.isEmpty() ? UI_T("não foi possível restaurar o modelo") : err, true);
            return;
        }
        QString note = res.value("note").toString();
        toast(note.isEmpty() ? UI_T("modelo de volta à lista") : note);
        current_id_ = id;
        loadState();
    });
}

void MainWindow::openPurgeDialog(const QJsonObject& m) {
    purge_pending_ = m;
    QDialog dlg(this);
    auto* v = new QVBoxLayout(&dlg);
    QString id = m.value("id").toString();
    QString display = m.value("display").toString();
    auto* title = new QLabel(UI_T("Excluir de vez %1").arg(display.isEmpty() ? id : display));
    title->setProperty("class", "section-title");
    v->addWidget(title);

    QStringList info_parts;
    if (!id.isEmpty()) info_parts << id;
    info_parts << (m.value("custom").toBool(false) ? UI_T("build custom") : UI_T("padrão do projeto"));
    v->addWidget(hintLabel(info_parts.join(" · ")));

    QString config = m.value("config").toString();
    if (!config.isEmpty()) v->addWidget(hintLabel(UI_T("run config guardado: ") + config));

    v->addWidget(hintLabel(
        UI_T("Isso apaga só o run config que está em “Fora da lista”: ele deixa de existir, então nem "
        "Restaurar o traz de volta. ") +
        (m.value("bytes").toDouble(0) > 0
             ? UI_T("Os pesos (%1) continuam no disco, ").arg(jq::gb(m.value("bytes").toDouble(0)))
             : UI_T("Os pesos continuam no disco, ")) +
        UI_T("assim como o pack compartilhado — a caixa de excluir pesos é a da remoção normal, não esta.")));

    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel(UI_T("digite o id (ou o nome) do modelo para confirmar")));
    auto* typed = new QLineEdit;
    typed->setPlaceholderText(id);
    row->addWidget(typed, 1);
    auto* row_widget = new QWidget;
    row_widget->setLayout(row);
    v->addWidget(row_widget);
    v->addWidget(hintLabel(
        UI_T("Apaga só o run config que está em “Fora da lista”. Os pesos e o pack compartilhado continuam "
        "no disco; o modelo pode ser reimportado depois.")));

    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* cancel = new QPushButton(UI_T("Cancelar"));
    auto* ok = new QPushButton(UI_T("Excluir o run config"));
    ok->setProperty("class", "danger");
    ok->setEnabled(false);
    buttons->addWidget(cancel);
    buttons->addWidget(ok);
    v->addLayout(buttons);

    auto sync = [&]() {
        ok->setEnabled(typed_matches(typed->text(), {id, display}));
    };
    connect(typed, &QLineEdit::textChanged, this, [&](const QString&) { sync(); });
    connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
    sync();
    typed->setFocus();

    if (dlg.exec() != QDialog::Accepted) return;
    confirmPurge(typed->text().trimmed());
}

void MainWindow::confirmPurge(const QString& typed) {
    QJsonObject m = purge_pending_;
    if (m.isEmpty()) return;
    QString id = m.value("id").toString();
    QString display = m.value("display").toString();
    if (!typed_matches(typed, {id, display})) {
        toast(UI_T("digite %1 (ou o nome do modelo) para confirmar").arg(id), true);
        return;
    }
    bridge_->call([id, typed] { return api::model_purge(id.toStdString(), typed.toStdString()); },
                  [this](const QJsonValue& v) {
                      QJsonObject res = to_obj(v);
                      if (res.contains("ok") && !res.value("ok").toBool(false)) {
                          QString err = res.value("error").toString();
                          if (err.isEmpty()) err = res.value("text").toString();
                          toast(err.isEmpty() ? UI_T("não foi possível apagar o run config") : err, true);
                          return;
                      }
                      QString note = res.value("note").toString();
                      toast(note.isEmpty() ? UI_T("run config apagado de vez") : note);
                      loadState();
                  });
}

void MainWindow::renderRemovedModels(const QJsonArray& rows) {
    while (QLayoutItem* it = removed_layout_->takeAt(0)) {
        if (QWidget* w = it->widget()) w->deleteLater();
        delete it;
    }
    removed_wrap_->setVisible(!rows.isEmpty());
    for (const QJsonValue& rv : rows) {
        QJsonObject m = rv.toObject();
        QString id = m.value("id").toString();
        QString display = m.value("display").toString();

        auto* row = new QFrame;
        row->setProperty("class", "engine-row");
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(8, 6, 8, 6);
        h->setSpacing(8);

        auto* main = new QWidget;
        auto* mv = new QVBoxLayout(main);
        mv->setContentsMargins(0, 0, 0, 0);
        mv->setSpacing(2);
        auto* top = new QHBoxLayout;
        auto* name = new QLabel(display.isEmpty() ? id : display);
        name->setProperty("class", "engine-name");
        top->addWidget(name);
        top->addWidget(tagLabel("warn", UI_T("fora da lista")));
        top->addStretch(1);
        mv->addLayout(top);
        QStringList sub_parts;
        if (!id.isEmpty()) sub_parts << id;
        sub_parts << (m.value("custom").toBool(false) ? UI_T("build custom") : UI_T("padrão do projeto"));
        QString config = m.value("config").toString();
        if (!config.isEmpty()) sub_parts << config;
        auto* sub = new QLabel(sub_parts.join(" · "));
        sub->setProperty("class", "hint");
        sub->setToolTip(config);
        mv->addWidget(sub);
        h->addWidget(main, 1);

        auto* restore = new QPushButton("Restaurar");
        restore->setToolTip(UI_T("Devolve o run config ao lugar original e o modelo à lista"));
        connect(restore, &QPushButton::clicked, this, [this, id] { restoreModel(id); });
        h->addWidget(restore);

        auto* del = new QPushButton("Excluir");
        del->setProperty("class", "danger");
        del->setToolTip(UI_T("Apaga de vez o run config guardado (os pesos ficam no disco)"));
        connect(del, &QPushButton::clicked, this, [this, m] { openPurgeDialog(m); });
        h->addWidget(del);

        removed_layout_->addWidget(row);
    }
}

void MainWindow::confirmModelRemove(bool del, const QString& typed) {
    QJsonObject m = model_pending_;
    if (m.isEmpty()) return;
    QString id = m.value("id").toString();
    QString display = m.value("display").toString();
    if (del && !typed_matches(typed, {id, display})) {
        /* com a caixinha marcada, ou confirma o apagar ou nada acontece */
        toast(UI_T("para apagar os pesos, digite %1 na caixa de confirmação").arg(id), true);
        return;
    }
    bridge_->call(
        [id, del, typed] {
            return api::model_remove(id.toStdString(), del ? "delete" : "unlist", del,
                                     typed.toStdString());
        },
        [this, del](const QJsonValue& v) {
            QJsonObject res = to_obj(v);
            if (res.contains("ok") && !res.value("ok").toBool(false)) {
                QString err = res.value("error").toString();
                if (err.isEmpty()) err = res.value("text").toString();
                toast(err.isEmpty() ? UI_T("o Strata recusou a remoção") : err, true);
                return;
            }
            model_pending_ = QJsonObject();
            current_id_.clear();
            QString note = res.value("note").toString();
            toast(note.isEmpty()
                      ? (del ? UI_T("modelo e pesos apagados") : UI_T("modelo removido da lista (pesos mantidos)"))
                      : note);
            loadState();
        });
}

// ---------------------------------------------------------------- adicionar modelo

void MainWindow::checkPath() {
    QString path = le_path_->text().trimmed();
    if (path.isEmpty()) { toast(UI_T("informe uma pasta ou arquivo .gguf"), true); return; }
    btn_check_->setEnabled(false);
    check_out_->show();
    check_out_->setPlainText(UI_T("lendo os arquivos com o strata scan (só leitura)…"));
    bridge_->call([path] { return api::add_check(path.toStdString(), "", ""); },
                  [this, path](const QJsonValue& v) {
                      QJsonObject res = to_obj(v);
                      btn_check_->setEnabled(true);
                      QJsonValue scan_v = res.value("scan");
                      if (!scan_v.isObject()) {
                          QString err = res.value("error").toString();
                          check_out_->setPlainText(err.isEmpty() ? pretty_json(res) : err);
                          toast(err.isEmpty() ? UI_T("não foi possível ler estes arquivos") : err, true);
                          return;
                      }
                      QJsonObject scan = scan_v.toObject();

                      // resume o scan em linhas curtas
                      QStringList lines;
                      lines << UI_T("caminho: %1 · %2 · nada foi escrito")
                                   .arg(scan.value("path").toString().isEmpty()
                                            ? "?"
                                            : scan.value("path").toString(),
                                        scan.value("kind").toString().isEmpty()
                                            ? "?"
                                            : scan.value("kind").toString());
                      for (const QJsonValue& fv : to_arr(scan.value("files"))) {
                          QJsonObject f = fv.toObject();
                          QString role = f.value("role").toString();
                          QString line = UI_T("  %1 %2 · %3")
                                             .arg(role.isEmpty() ? "?" : role.leftJustified(8),
                                                  f.value("name").toString(),
                                                  jq::gb(f.value("bytes").toDouble(0)));
                          QString arch = f.value("arch").toString();
                          if (!arch.isEmpty()) line += " · " + arch;
                          QString verified = f.value("verified").toString();
                          if (!verified.isEmpty()) line += UI_T(" · conferido: ") + verified;
                          lines << line;
                      }
                      lines << "";
                      QJsonArray builds = to_arr(res.contains("builds") ? res.value("builds")
                                                                        : scan.value("builds"));
                      if (builds.isEmpty()) lines << UI_T("! o Strata não reconheceu aqui um modelo que ele rode");
                      for (const QJsonValue& bv : builds) {
                          QJsonObject b = bv.toObject();
                          lines << UI_T("modelo: %1 %2 — %3%4")
                                           .arg(b.value("family").toString(),
                                                b.value("model").toString(),
                                                b.value("state").toString().isEmpty()
                                                    ? "?"
                                                    : b.value("state").toString(),
                                                b.value("can_start").toBool(false)
                                                    ? UI_T(" · pronto para registrar")
                                                    : UI_T(" · incompleto"));
                          for (const QJsonValue& fvv : to_arr(b.value("files"))) {
                              QJsonObject f = fvv.toObject();
                              lines << UI_T("   %1 = %2").arg(f.value("role").toString(),
                                                                 f.value("path").toString());
                          }
                      }
                      for (const QJsonValue& mv : to_arr(scan.value("missing")))
                          lines << UI_T("! falta: %1").arg(mv.isString() ? mv.toString()
                                                                            : pretty_json(mv));
                      for (const QJsonValue& nv : to_arr(scan.value("notes")))
                          lines << "· " + nv.toString();
                      lines << "";
                      lines << UI_T("saída completa do strata scan:");
                      lines << pretty_json(scan_v);
                      check_out_->setPlainText(lines.join("\n"));

                      // usa a build escolhida ou, sem ela, a primeira da lista
                      QJsonObject build = res.value("build").toObject();
                      if (build.isEmpty() && !builds.isEmpty()) build = builds.first().toObject();
                      if (!build.isEmpty()) {
                          if (a_family_->text().trimmed().isEmpty())
                              a_family_->setText(build.value("family").toString());
                          if (a_model_->text().trimmed().isEmpty())
                              a_model_->setText(build.value("model").toString());
                          if (a_label_->text().trimmed().isEmpty())
                              a_label_->setText(suggest_label(path, build));
                      }
                      bool ok = false;
                      for (const QJsonValue& bv : builds)
                          if (bv.toObject().value("can_start").toBool(false)) ok = true;
                      if (!ok) {
                          toast(UI_T("arquivos lidos, mas o conjunto está incompleto: veja o que falta acima"),
                                true);
                          return;
                      }
                      toast(UI_T("reconhecido: %1 %2 · pronto para registrar")
                                .arg(build.value("family").toString(),
                                     build.value("model").toString()));
                  });
}

void MainWindow::installModel() {
    QString path = le_path_->text().trimmed();
    QString family = a_family_->text().trimmed();
    QString model = a_model_->text().trimmed();
    QString label = a_label_->text().trimmed();
    QString context = a_context_->text().trimmed();
    bool vision = a_vision_->isChecked();

    if (path.isEmpty()) { toast(UI_T("informe a pasta dos pesos (passo 1)"), true); return; }
    if (label.isEmpty()) {
        toast(UI_T("o nome é obrigatório: sem ele o Strata gravaria por cima do run config oficial"), true);
        return;
    }
    QStringList alvo_parts;
    if (!family.isEmpty()) alvo_parts << family;
    if (!model.isEmpty()) alvo_parts << model;
    QString alvo = alvo_parts.isEmpty() ? UI_T("o modelo reconhecido no passo 1") : alvo_parts.join(" ");

    QMessageBox::StandardButton ans = QMessageBox::question(
        this, UI_T("Preparar e registrar"),
        UI_T("Preparar e registrar \"%1\" como build seu de %2?\n\n"
                "O Strata confere os arquivos e prepara os dados de runtime (pode demorar e ocupar "
                "bastante disco). Nada é iniciado: o motor só sobe quando você pedir.")
            .arg(label, alvo),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (ans != QMessageBox::Yes) return;

    btn_install_->setEnabled(false);
    bridge_->call(
        [path, family, model, label, context, vision] {
            sjson::Json ctx;
            if (!context.isEmpty()) {
                bool is_num = false;
                context.toDouble(&is_num);
                if (is_num) ctx = sjson::Json::integer(context.toLongLong());
                else ctx = sjson::Json::string(context.toStdString());
            }
            return api::add_install(path.toStdString(), family.toStdString(), model.toStdString(),
                                    label.toStdString(), ctx, vision);
        },
        [this](const QJsonValue& v) {
            QJsonObject res = to_obj(v);
            btn_install_->setEnabled(true);
            if (!res.value("ok").toBool(false)) {
                QString err = res.value("error").toString();
                toast(err.isEmpty() ? UI_T("não foi possível iniciar") : err, true);
                return;
            }
            toast(UI_T("Preparando em segundo plano — o progresso aparece abaixo"));
            pollJob();
        });
}

QString MainWindow::jobText(const QJsonObject& job) {
    if (job.value("running").toBool(false)) return UI_T("em execução");
    QJsonValue ok = job.value("ok");
    if (ok.isBool() && ok.toBool()) return UI_T("concluído");
    if (ok.isBool() && !ok.toBool())
        return UI_T("falhou (código %1)").arg(jval_text(job.value("code")));
    return job.contains("log") ? UI_T("terminou (código desconhecido)") : UI_T("parado");
}

void MainWindow::pollJob() {
    bridge_->call([] { return api::job(); }, [this](const QJsonValue& v) {
        QJsonObject res = to_obj(v);
        bool was_running = job_.value("running").toBool(false);
        job_ = res;
        job_state_->setText(jobText(res));
        if (res.contains("log")) {
            QStringList out;
            for (const QJsonValue& l : to_arr(res.value("lines"))) out << l.toString();
            if (out.isEmpty()) job_out_->setPlainText(UI_T("(sem saída ainda)"));
            else setLogFeed(job_out_, out);
        }
        btn_install_->setEnabled(!res.value("running").toBool(false));
        if (res.value("running").toBool(false)) {
            // idem: só religa o timer com a janela visível (resumePolling() cobre a volta)
            if (!job_timer_->isActive() && isVisible()) job_timer_->start();
            return;
        }
        if (job_timer_->isActive()) job_timer_->stop();
        if (was_running) {
            // a tarefa terminou agora: diz o que aconteceu
            QJsonValue ok = res.value("ok");
            if (ok.isBool() && !ok.toBool()) {
                toast(UI_T("a tarefa falhou (código %1): veja o fim da saída abaixo")
                          .arg(jval_text(res.value("code"))),
                      true);
            } else {
                toast(UI_T("tarefa concluída: a lista de modelos foi relida"));
                loadState();
            }
        }
    });
}

// ---------------------------------------------------------------- global

void MainWindow::fillGlobal() {
    g_data_dir_->setText(global_.value("data_dir").toString());
    g_api_key_->clear();
    bool has_key = global_.value("api_key").toBool(false);
    g_api_key_->setPlaceholderText(has_key ? UI_T("chave definida · digite para trocar")
                                           : UI_T("deixe em branco para não exigir chave"));
    g_other_devices_->setChecked(global_.value("other_devices").toBool(false));

    grid_clear(global_info_grid_);
    QStringList installs;
    for (const QJsonValue& d : to_arr(global_.value("installs"))) installs << d.toString();
    auto add_row = [&](int row, const QString& k, const QString& v) {
        auto* dt = new QLabel(k);
        dt->setProperty("class", "dt");
        auto* dd = new QLabel(v);
        dd->setTextInteractionFlags(Qt::TextSelectableByMouse);
        dd->setWordWrap(true);
        global_info_grid_->addWidget(dt, row, 0);
        global_info_grid_->addWidget(dd, row, 1);
    };
    add_row(0, UI_T("arquivo de settings"),
            global_.value("settings_file").toString().isEmpty() ? "—"
                                                                : global_.value("settings_file").toString());
    add_row(1, UI_T("instalações"), installs.isEmpty() ? "—" : installs.join("\n"));
}

void MainWindow::saveGlobal() {
    QJsonObject payload;
    payload.insert("data_dir", g_data_dir_->text().trimmed());
    payload.insert("api_key", g_api_key_->text().trimmed());
    payload.insert("other_devices", g_other_devices_->isChecked());
    btn_save_global_->setEnabled(false);
    bridge_->call([payload] { return api::global_save(jq::to_json(QJsonValue(payload))); },
                  [this](const QJsonValue& v) {
                      QJsonObject res = to_obj(v);
                      btn_save_global_->setEnabled(true);
                      if (!res.value("ok").toBool(false)) {
                          QString err = res.value("error").toString();
                          toast(err.isEmpty() ? UI_T("falha ao salvar") : err, true);
                          return;
                      }
                      global_state_->setText(UI_T("salvo"));
                      toast(UI_T("Configuração global gravada"));
                      loadState();
                  });
}

// ---------------------------------------------------------------- motores

void MainWindow::renderEngines(const QJsonObject& engines) {
    while (QLayoutItem* it = engine_list_layout_->takeAt(0)) {
        if (QWidget* w = it->widget()) w->deleteLater();
        delete it;
    }
    QJsonArray list = to_arr(engines.value("engines"));
    engine_total_->setText(list.isEmpty()
                               ? "nenhum"
                               : UI_T("%1 · %2").arg(list.size())
                                     .arg(jq::gb(engines.value("total_bytes").toDouble(0))));
    renderRemovedEngines(engines);

    if (list.isEmpty()) {
        QString note = engines.value("note").toString();
        engine_list_layout_->addWidget(hintLabel(note.isEmpty()
            ? UI_T("Nenhum motor na lista. O Strata precisa de um motor para rodar qualquer modelo: use “Atualizar / reinstalar motor” ou restaure um dos que estão fora da lista.")
            : UI_T("Nenhum motor encontrado (%1).").arg(note)));
        return;
    }

    // agrupa por família, na ordem da lista
    QVector<QString> fam_order;
    QHash<QString, QString> fam_title;
    QHash<QString, QVector<QJsonObject>> fam_rows;
    for (const QJsonValue& ev : list) {
        QJsonObject e = ev.toObject();
        QString key = e.value("family").toString();
        if (key.isEmpty()) key = "qwen";
        if (!fam_rows.contains(key)) {
            fam_order << key;
            fam_title.insert(key, e.value("family_title").toString().isEmpty()
                                          ? key
                                          : e.value("family_title").toString());
        }
        fam_rows[key].append(e);
    }
    for (const QString& key : fam_order) {
        auto* head = new QLabel(key == "qwen"
                                    ? UI_T("Qwen e outros modelos")
                                    : UI_T("forma ") + fam_title.value(key).replace("shape:", ""));
        head->setProperty("class", "engine-fam");
        engine_list_layout_->addWidget(head);
        for (const QJsonObject& e : fam_rows.value(key)) {
            // --- linha do motor ---
            auto* row = new QFrame;
            row->setProperty("class", e.value("active") == QJsonValue(true) ? "engine-row in-use"
                                                                            : "engine-row");
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(8, 6, 8, 6);
            h->setSpacing(8);

            auto* main = new QWidget;
            auto* mv = new QVBoxLayout(main);
            mv->setContentsMargins(0, 0, 0, 0);
            mv->setSpacing(2);
            auto* top = new QHBoxLayout;
            top->setSpacing(6);
            QString name = e.value("version").toString();
            if (name.isEmpty()) name = e.value("folder").toString();
            auto* name_lab = new QLabel(name);
            name_lab->setProperty("class", "engine-name");
            top->addWidget(name_lab);

            QJsonValue active = e.value("active");
            bool active_true = active.isBool() && active.toBool();
            bool unknown = active.isNull() || active.isUndefined();
            if (active_true) top->addWidget(tagLabel("ready", UI_T("em uso")));
            else if (unknown) top->addWidget(tagLabel("warn", UI_T("em uso? não confirmado")));
            if (e.value("newest").toBool(false)) top->addWidget(tagLabel("count", UI_T("mais novo")));
            if (e.value("local").toBool(false) || !e.value("signed").toBool(false))
                top->addWidget(tagLabel("warn", "local"));
            top->addStretch(1);
            mv->addLayout(top);

            QStringList sub_parts;
            QString folder = e.value("folder").toString();
            if (folder != e.value("version").toString() && !folder.isEmpty()) sub_parts << folder;
            QString backend = e.value("backend").toString();
            if (backend.isEmpty()) backend = e.value("platform").toString();
            if (!backend.isEmpty()) sub_parts << backend;
            sub_parts << jq::gb(e.value("bytes").toDouble(0));
            auto* sub = new QLabel(sub_parts.join(" · "));
            sub->setProperty("class", "hint");
            mv->addWidget(sub);
            h->addWidget(main, 1);

            auto* btn = new QPushButton;
            btn->setProperty("class", "danger");
            if (e.value("running").toBool(false)) {
                btn->setEnabled(false);
                btn->setText(UI_T("em execução"));
                btn->setToolTip(UI_T("Um programa está usando este motor agora (modelo rodando): pare o modelo antes."));
            } else {
                btn->setText(unknown ? UI_T("Remover da lista (em uso?)…") : UI_T("Remover da lista…"));
                btn->setToolTip(active_true
                    ? UI_T("É o motor em uso: sai da lista (a pasta fica) ou é apagado, se você marcar a caixinha")
                    : UI_T("Tira o motor da lista mantendo a pasta, ou apaga o módulo se marcar a caixinha"));
                connect(btn, &QPushButton::clicked, this, [this, e] { openEngineDialog(e); });
            }
            h->addWidget(btn);
            engine_list_layout_->addWidget(row);
        }
    }
    QString note = engines.value("note").toString();
    if (!note.isEmpty()) engine_list_layout_->addWidget(hintLabel(note));
}

void MainWindow::renderRemovedEngines(const QJsonObject& engines) {
    while (QLayoutItem* it = engine_removed_layout_->takeAt(0)) {
        if (QWidget* w = it->widget()) w->deleteLater();
        delete it;
    }
    QJsonArray list = to_arr(engines.value("removed"));
    engine_removed_wrap_->setVisible(!list.isEmpty());
    for (const QJsonValue& ev : list) {
        QJsonObject e = ev.toObject();
        QString name = e.value("version").toString();
        if (name.isEmpty()) name = e.value("folder").toString();

        auto* row = new QFrame;
        row->setProperty("class", "engine-row");
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(8, 6, 8, 6);
        h->setSpacing(8);

        auto* main = new QWidget;
        auto* mv = new QVBoxLayout(main);
        mv->setContentsMargins(0, 0, 0, 0);
        mv->setSpacing(2);
        auto* top = new QHBoxLayout;
        auto* name_lab = new QLabel(name);
        name_lab->setProperty("class", "engine-name");
        top->addWidget(name_lab);
        top->addWidget(tagLabel("warn", UI_T("fora da lista")));
        top->addStretch(1);
        mv->addLayout(top);
        QStringList sub_parts;
        QString folder = e.value("folder").toString();
        if (!folder.isEmpty()) sub_parts << folder;
        sub_parts << jq::gb(e.value("bytes").toDouble(0));
        auto* sub = new QLabel(sub_parts.join(" · "));
        sub->setProperty("class", "hint");
        mv->addWidget(sub);
        h->addWidget(main, 1);

        auto* restore = new QPushButton("Restaurar");
        restore->setToolTip(UI_T("Devolve a pasta ao lugar original e o motor à lista"));
        QString family = e.value("family").toString();
        connect(restore, &QPushButton::clicked, this, [this, family, folder] {
            bridge_->call([family, folder] {
                return api::engine_restore(family.toStdString(), folder.toStdString());
            }, [this](const QJsonValue& v) {
                QJsonObject res = to_obj(v);
                if (res.contains("ok") && !res.value("ok").toBool(false)) {
                    QString err = res.value("error").toString();
                    toast(err.isEmpty() ? UI_T("não foi possível restaurar o motor") : err, true);
                    return;
                }
                QString note = res.value("note").toString();
                toast(note.isEmpty() ? UI_T("motor de volta à lista") : note);
                loadState();
            });
        });
        h->addWidget(restore);
        engine_removed_layout_->addWidget(row);
    }
}

void MainWindow::reloadEngines() {
    bridge_->call([] { return api::engines(true); }, [this](const QJsonValue& v) {
        QJsonObject res = to_obj(v);
        if (res.contains("ok") && !res.value("ok").toBool(false)) {
            engines_ = res;
            renderEngines(res);
            toast(UI_T("lista de motores atualizada"));
        } else {
            QString err = res.value("error").toString();
            toast(err.isEmpty() ? UI_T("não foi possível ler os motores") : err, true);
        }
    });
}

void MainWindow::engineUpdate() {
    btn_engine_update_->setEnabled(false);
    engine_state_->setText(UI_T("chamando strata components update…"));
    bridge_->call([] { return api::engine_update(false); }, [this](const QJsonValue& v) {
        QJsonObject res = to_obj(v);
        btn_engine_update_->setEnabled(true);
        if (!res.value("ok").toBool(false)) {
            QString err = res.value("error").toString();
            toast(err.isEmpty() ? UI_T("não foi possível iniciar a atualização") : err, true);
            return;
        }
        toast(UI_T("Motor: atualização rodando em segundo plano (veja “Progresso”)"));
        engine_state_->setText(UI_T("em segundo plano"));
        pollJob();
    });
}

void MainWindow::openEngineDialog(const QJsonObject& e) {
    engine_pending_ = e;
    QString name = e.value("version").toString();
    if (name.isEmpty()) name = e.value("folder").toString();
    QJsonValue active = e.value("active");
    bool in_use = (active.isBool() && active.toBool()) || active.isNull() || active.isUndefined();

    QDialog dlg(this);
    auto* v = new QVBoxLayout(&dlg);
    auto* title = new QLabel(UI_T("Remover %1 da lista").arg(name));
    title->setProperty("class", "section-title");
    v->addWidget(title);

    QString family = e.value("family").toString();
    QStringList info_parts;
    info_parts << (family == "qwen" || family.isEmpty()
                       ? UI_T("Qwen e outros modelos")
                       : UI_T("forma ") + family.replace("shape:", ""));
    info_parts << UI_T("versão %1").arg(name);
    info_parts << jq::gb(e.value("bytes").toDouble(0));
    QString path = e.value("path").toString();
    if (path.isEmpty()) path = e.value("folder").toString();
    if (!path.isEmpty()) info_parts << path;
    v->addWidget(hintLabel(info_parts.join(" · ")));

    auto* del = new QCheckBox(UI_T("excluir o módulo — apagar a pasta do motor do disco"));
    v->addWidget(del);

    auto* warn = hintLabel(QString());
    warn->setWordWrap(true);
    v->addWidget(warn);

    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel(UI_T("digite a versão para confirmar a exclusão do motor em uso")));
    auto* typed = new QLineEdit;
    typed->setPlaceholderText(UI_T("0.1.73"));
    row->addWidget(typed, 1);
    auto* typed_wrap = new QWidget;
    typed_wrap->setLayout(row);
    typed_wrap->hide();
    v->addWidget(typed_wrap);
    v->addWidget(hintLabel(UI_T("Sem motor nada inicia até reinstalar; por isso a versão digitada.")));

    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* cancel = new QPushButton(UI_T("Cancelar"));
    auto* ok = new QPushButton(UI_T("Remover da lista"));
    buttons->addWidget(cancel);
    buttons->addWidget(ok);
    v->addLayout(buttons);

    auto sync = [&]() {
        bool del_on = del->isChecked();
        typed_wrap->setVisible(del_on && in_use);
        ok->setText(del_on ? UI_T("Excluir o módulo") : UI_T("Remover da lista"));
        ok->setProperty("class", del_on ? "danger" : "primary");
        ok->style()->unpolish(ok);
        ok->style()->polish(ok);
        if (del_on) {
            warn->setText(in_use
                ? UI_T("Vai APAGAR a pasta do motor em uso (%1); por isso a versão digitada é "
                          "obrigatória. Modelos, pesos e ajustes não são tocados, mas nada inicia até "
                          "reinstalar.")
                      .arg(jq::gb(e.value("bytes").toDouble(0)))
                : UI_T("Vai APAGAR a pasta deste motor (%1). Modelos, pesos e ajustes não são "
                          "tocados; para usá-lo de novo será preciso baixar outra vez.")
                      .arg(jq::gb(e.value("bytes").toDouble(0))));
        } else {
            warn->setText(in_use
                ? UI_T("Só sai da lista: a pasta continua no disco e volta com “Restaurar”, mas o Strata "
                  "fica sem motor até você restaurar ou reinstalar.")
                : UI_T("Só sai da lista: a pasta continua no disco e volta com “Restaurar”."));
        }
    };
    connect(del, &QCheckBox::toggled, this, [&](bool) { sync(); });
    connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
    sync();

    if (dlg.exec() != QDialog::Accepted) return;
    confirmEngineRemove(del->isChecked(), typed->text().trimmed());
}

void MainWindow::confirmEngineRemove(bool del, const QString& typed) {
    QJsonObject e = engine_pending_;
    if (e.isEmpty()) return;
    QString folder = e.value("folder").toString();
    QString family = e.value("family").toString();
    QJsonValue active = e.value("active");
    bool in_use = (active.isBool() && active.toBool()) || active.isNull() || active.isUndefined();
    if (del && in_use && typed.isEmpty()) {
        toast(UI_T("digite a versão do motor para confirmar a exclusão"), true);
        return;
    }
    bridge_->call(
        [folder, family, del, in_use, typed] {
            return api::engine_remove(folder.toStdString(), family.toStdString(),
                                      del && in_use, typed.toStdString(),
                                      del ? "delete" : "unlist");
        },
        [this, del](const QJsonValue& v) {
            QJsonObject res = to_obj(v);
            if (res.contains("ok") && !res.value("ok").toBool(false)) {
                QString err = res.value("error").toString();
                if (err.isEmpty()) err = res.value("text").toString();
                toast(err.isEmpty() ? UI_T("o Strata recusou a remoção") : err, true);
                return;
            }
            engine_pending_ = QJsonObject();
            QString note = res.value("note").toString();
            toast(note.isEmpty() ? (del ? UI_T("módulo apagado do disco") : UI_T("motor removido da lista")) : note);
            loadState();
        });
}

// ---------------------------------------------------------------- diagnóstico

void MainWindow::doctor() {
    diag_out_->setPlainText(UI_T("executando strata doctor…"));
    btn_doctor_->setEnabled(false);
    bridge_->call([] { return api::doctor(); }, [this](const QJsonValue& v) {
        QJsonObject res = to_obj(v);
        btn_doctor_->setEnabled(true);

        QJsonValue parsed = res.value("json");
        if (!parsed.isObject() && res.value("text").isString()) {
            try {
                parsed = jq::from_json(sjson::parse(res.value("text").toString().toStdString()));
            } catch (...) {
                parsed = QJsonValue();
            }
        }
        QJsonValue report_v = parsed.toObject().value("report");
        if (!report_v.isObject()) {
            QString text = res.value("text").toString();
            if (text.isEmpty()) text = res.value("error").toString();
            if (text.isEmpty()) text = pretty_json(res);
            diag_out_->setPlainText(text);
            bool ok = res.value("ok").toBool(false);
            toast(ok ? UI_T("diagnóstico concluído") : UI_T("diagnóstico com problemas"), !ok);
            return;
        }
        QJsonObject report = report_v.toObject();
        QStringList lines;
        lines << UI_T("situação: %1").arg(report.value("ok").toBool(false) ? UI_T("tudo certo")
                                                                              : UI_T("há problemas"));
        for (const QJsonValue& cv : to_arr(report.value("components"))) {
            QJsonObject c = cv.toObject();
            QString line = UI_T("· %1: %2").arg(c.value("name").toString(),
                                                   c.value("status").toString());
            QString version = c.value("version").toString();
            if (!version.isEmpty()) line += " " + version;
            lines << line;
        }
        for (const QJsonValue& iv : to_arr(report.value("issues"))) {
            QJsonObject i = iv.toObject();
            lines << UI_T("! [%1] %2: %3")
                         .arg(i.value("severity").toString(), i.value("code").toString(),
                              i.value("message").toString());
        }
        if (report.contains("devices_selected"))
            lines << UI_T("dispositivos: ") + pretty_json(report.value("devices_selected"));
        diag_out_->setPlainText(lines.join("\n") + UI_T("\n\nRelatório completo:\n") + pretty_json(parsed));
        bool ok = report.value("ok").toBool(false);
        toast(ok ? UI_T("diagnóstico concluído sem problemas") : UI_T("diagnóstico apontou problemas"), !ok);
    });
}

void MainWindow::logs() {
    diag_out_->setPlainText(UI_T("lendo log…"));
    bridge_->call([] { return api::logs(200); }, [this](const QJsonValue& v) {
        QJsonObject res = to_obj(v);
        QStringList out;
        for (const QJsonValue& l : to_arr(res.value("lines"))) out << l.toString();
        QString text = out.isEmpty() ? res.value("error").toString() : out.join("\n");
        diag_out_->setPlainText(text.isEmpty() ? UI_T("(log vazio)") : text);
    });
}

// ---------------------------------------------------------------- utilitários

void MainWindow::toast(const QString& text, bool err) {
    Q_UNUSED(err);
    statusBar()->showMessage(text, 4200);
}

void MainWindow::reveal(const QString& path, const QString& label) {
    if (path.isEmpty()) { toast(UI_T("caminho indisponível"), true); return; }
    bridge_->call([path] { return api::reveal(path.toStdString()); },
                  [this, label](const QJsonValue& v) {
                      QJsonObject res = to_obj(v);
                      if (!res.value("ok").toBool(false)) {
                          QString err = res.value("error").toString();
                          toast(err.isEmpty() ? UI_T("não foi possível abrir") : err, true);
                          return;
                      }
                      QString opened = res.value("opened").toString();
                      toast(UI_T("Aberto: %1").arg(label.isEmpty() ? opened : label));
                  });
}

void MainWindow::copyText(const QString& text, const QString& what) {
    QApplication::clipboard()->setText(text);
    toast(UI_T("%1 copiado").arg(what));
}

void MainWindow::openUrl(const QUrl& url) {
    QDesktopServices::openUrl(url);
}

// ---------------------------------------------------------------- view: ajustes

QWidget* MainWindow::buildSettingsView() {
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* page = new QWidget;
    auto* page_v = new QVBoxLayout(page);
    page_v->setContentsMargins(2, 12, 12, 16);
    page_v->setSpacing(12);

    settings_body_ = new QWidget;
    settings_body_->hide();
    auto* body = new QVBoxLayout(settings_body_);
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(12);
    page_v->addWidget(settings_body_);
    scroll->setWidget(page);

    auto two_col_grid = []() {
        auto* g = new QGridLayout;
        g->setSpacing(16);
        g->setColumnStretch(0, 1);
        g->setColumnStretch(1, 1);
        return g;
    };
    auto selected_model = [this]() {
        QJsonObject m;
        for (const QJsonValue& mv : models_)
            if (mv.toObject().value("id").toString() == current_id_) { m = mv.toObject(); break; }
        return m;
    };

    // --- barra de ações no topo: estado dos saves + descartar/salvar ---------
    auto* topbar = new QFrame;
    topbar->setProperty("class", "card");
    auto* tb = new QHBoxLayout(topbar);
    tb->setContentsMargins(14, 9, 12, 9);
    tb->setSpacing(10);
    tb->addWidget(infoTip(UI_T(
        "Tudo nesta aba é gravado no run config do modelo (strata-<id>.json) e vale no próximo "
        "início do motor. Antes de salvar, o arquivo atual é copiado para .bak-<data>.")));
    save_state_ = new QLabel;
    save_state_->setProperty("class", "hint");
    tb->addWidget(save_state_, 1);
    btn_discard_ = new QPushButton(UI_T("Descartar"));
    btn_discard_->setProperty("class", "ghost");
    btn_discard_->setToolTip(UI_T("Volta o formulário aos valores gravados no disco"));
    connect(btn_discard_, &QPushButton::clicked, this, [this, selected_model] {
        QJsonObject m = selected_model();
        if (!m.isEmpty()) { fillSettings(m); toast(UI_T("alterações descartadas")); }
    });
    btn_save_ = new QPushButton(UI_T("Salvar alterações"));
    btn_save_->setProperty("class", "primary");
    connect(btn_save_, &QPushButton::clicked, this, &MainWindow::saveModel);
    tb->addWidget(btn_discard_);
    tb->addWidget(btn_save_);
    body->addWidget(topbar);

    // --- card: este modelo (identidade + arquivos) ---------------------------
    info_card_ = card(body, UI_T("Este modelo"), QString(), &id_tag_);
    info_grid_ = new QGridLayout;
    info_grid_->setSpacing(4);
    info_grid_->setColumnStretch(1, 1);
    auto* info_v = static_cast<QVBoxLayout*>(info_card_->layout());
    info_v->insertLayout(2, info_grid_);

    auto* info_row = new QHBoxLayout;
    info_row->setSpacing(8);
    auto* btn_reveal_config = new QPushButton(UI_T("Abrir pasta do config"));
    btn_reveal_config->setProperty("class", "ghost");
    connect(btn_reveal_config, &QPushButton::clicked, this, [this, selected_model] {
        QJsonObject m = selected_model();
        reveal(m.value("path").toString(), UI_T("pasta do config"));
    });
    auto* btn_reveal_model = new QPushButton(UI_T("Abrir pasta dos pesos"));
    btn_reveal_model->setProperty("class", "ghost");
    connect(btn_reveal_model, &QPushButton::clicked, this, [this, selected_model] {
        QJsonObject m = selected_model();
        QJsonObject files = m.value("files").toObject();
        QString pack = files.value("pack").toString();
        if (pack.isEmpty()) pack = m.value("custom_source").toString();
        if (pack.isEmpty()) pack = m.value("path").toString();
        reveal(pack, UI_T("pasta dos pesos"));
    });
    auto* btn_doctor_model = new QPushButton(UI_T("Ver diagnóstico"));
    btn_doctor_model->setProperty("class", "ghost");
    connect(btn_doctor_model, &QPushButton::clicked, this, [this] {
        tabs_->setCurrentIndex(3);
        doctor();
    });
    info_row->addWidget(btn_reveal_config);
    info_row->addWidget(btn_reveal_model);
    info_row->addWidget(btn_doctor_model);
    info_row->addStretch(1);
    info_v->addLayout(info_row);

    // --- card: executar o modelo (serve) --------------------------------------
    QFrame* serve_card = card(body, UI_T("Executar o modelo"), QString(), &serve_state_);
    serve_state_->setText(UI_T("parado"));
    auto* serve_v = static_cast<QVBoxLayout*>(serve_card->layout());

    auto* serve_row = new QHBoxLayout;
    serve_row->setSpacing(8);
    btn_serve_load_ = new QPushButton(UI_T("Carregar modelo"));
    btn_serve_load_->setProperty("class", "primary");
    btn_serve_load_->setToolTip(UI_T(
        "Sobe o motor com os ajustes deste run config — igual a strata serve no terminal. "
        "Nada é baixado nem copiado: o motor lê os pesos que já estão no disco."));
    connect(btn_serve_load_, &QPushButton::clicked, this, &MainWindow::loadModel);
    btn_serve_stop_ = new QPushButton(UI_T("Parar motor"));
    btn_serve_stop_->setEnabled(false);
    btn_serve_stop_->setToolTip(UI_T("Encerra o motor e libera a placa e a RAM"));
    connect(btn_serve_stop_, &QPushButton::clicked, this, &MainWindow::stopModel);
    btn_serve_open_ = new QPushButton(UI_T("abrir o chat"));
    btn_serve_open_->setProperty("class", "ghost");
    btn_serve_open_->setProperty("port", 8080);
    btn_serve_open_->hide();
    connect(btn_serve_open_, &QPushButton::clicked, this, [this] {
        openUrl(QUrl(UI_T("http://127.0.0.1:%1/")
                         .arg(btn_serve_open_->property("port").toInt())));
    });
    serve_note_ = new QLabel;
    serve_note_->setProperty("class", "hint");
    serve_note_->setWordWrap(true);
    serve_row->addWidget(btn_serve_load_);
    serve_row->addWidget(btn_serve_stop_);
    serve_row->addWidget(btn_serve_open_);
    serve_row->addWidget(serve_note_, 1);
    serve_v->addLayout(serve_row);

    serve_v->addWidget(hintLabel(UI_T(
        "Um modelo por vez: enquanto está carregado, a placa e a RAM ficam ocupadas.")));

    serve_log_ = logBox(8);
    serve_log_->hide();
    serve_v->addWidget(serve_log_);

    // “Usar também no terminal (perfil salvo)” — recolhível
    auto* term_box = new QWidget;
    auto* term_v = new QVBoxLayout(term_box);
    term_v->setContentsMargins(0, 2, 0, 0);
    term_v->setSpacing(6);
    term_v->addWidget(hintLabel(UI_T(
        "Grava um perfil do Strata apontando para este run config: o modelo passa a subir e descer "
        "também pelo terminal, como serviço de fundo.")));
    auto* term_row = new QHBoxLayout;
    term_row->setSpacing(8);
    btn_make_profile_ = new QPushButton(UI_T("Salvar como perfil do terminal"));
    connect(btn_make_profile_, &QPushButton::clicked, this, &MainWindow::makeProfile);
    term_profile_note_ = new QLabel;
    term_profile_note_->setProperty("class", "hint");
    term_profile_note_->setWordWrap(true);
    term_row->addWidget(btn_make_profile_);
    term_row->addWidget(term_profile_note_, 1);
    term_v->addLayout(term_row);
    profile_out_ = logBox(6);
    profile_out_->hide();
    term_v->addWidget(profile_out_);
    serve_v->addWidget(disclosureBtn(UI_T("Usar também no terminal (perfil salvo)"),
                                     UI_T("Usar também no terminal — ocultar"), term_box));
    serve_v->addWidget(term_box);

    // --- card: memória e contexto ---------------------------------------------
    QFrame* mem_card = card(body, UI_T("Memória e contexto"),
        UI_T("Quanta placa e RAM o modelo ocupa. Em branco, a flag não é gravada — vale o padrão."),
        nullptr);
    auto* mem_grid = two_col_grid();

    le_context_ = numberField(UI_T("auto"));
    mem_grid->addWidget(fieldBox(UI_T("--max-context"), le_context_,
        UI_T("tokens de contexto; vazio = padrão do engine."),
        UI_T("Capacidade do KV/estado em tokens; sem a flag o engine usa 4096. 32768 ≈ 24 "
                       "mil palavras. Contexto maior ocupa mais VRAM/RAM: se o motor não subir, volte "
                       "um degrau.")), 0, 0);

    le_kv_ = new QLineEdit;
    le_kv_->setPlaceholderText(UI_T("padrão (int8)"));
    auto* kv_complete = new QCompleter(
        QStringList{UI_T("int8"), UI_T("fp16"), UI_T("k8v4"),
                    UI_T("q4_0"), UI_T("fp8"), UI_T("auto")},
        le_kv_);
    kv_complete->setCaseSensitivity(Qt::CaseInsensitive);
    le_kv_->setCompleter(kv_complete);
    connect(le_kv_, &QLineEdit::textChanged, this, &MainWindow::markDirty);
    mem_grid->addWidget(fieldBox(UI_T("--kv"), le_kv_,
        UI_T("formato do cache K/V: fp16, int8, fp8, k8v4 ou q4_0."),
        UI_T("Sozinho o engine aloca fp16; o Strata grava int8 (mesma qualidade, leitura "
                       "mais rápida). k8v4 e q4_0 gastam menos em contexto longo; fp8 só em CUDA.")),
        0, 1);

    le_kv_resident_ = numberField(UI_T("auto"));
    mem_grid->addWidget(fieldBox(UI_T("--kv-resident"), le_kv_resident_,
        UI_T("células de KV fixadas na VRAM (0 = tudo na VRAM)."),
        UI_T("KV streaming: mantém N células de cada camada QSA na VRAM (mínimo 20480) e "
                       "todo o K/V em RAM fixada; a VRAM liberada vai para os slots de experts. "
                       "0 (padrão) = tudo na VRAM; contexto de N células ou menos não é streamado.")),
        1, 0);

    le_vram_ = numberField(UI_T("auto"));
    mem_grid->addWidget(fieldBox(UI_T("--vram-reserve-mib"), le_vram_,
        UI_T("VRAM deixada livre para o desktop; vazio = automática."),
        UI_T("Se a decodificação cair, aumente; se faltar espaço, diminua ou baixe o "
                       "--max-context.")), 1, 1);

    le_prefill_ = numberField(UI_T("auto"));
    mem_grid->addWidget(fieldBox(UI_T("--prefill"), le_prefill_,
        UI_T("lote de leitura do prompt; auto = o maior até 8192."),
        UI_T("Processa o prompt em lotes de CHUNK tokens (exige --native). auto:16384 / "
                       "auto:32768 permitem lotes maiores.")), 2, 0);

    static_cast<QVBoxLayout*>(mem_card->layout())->addLayout(mem_grid);

    // --- card: velocidade e acesso ---------------------------------------------
    QFrame* speed_card = card(body, UI_T("Velocidade e acesso"),
        UI_T("Rascunho de tokens, pedidos simultâneos e a porta local do servidor."),
        nullptr);
    auto* speed_grid = two_col_grid();

    cb_mtp_ = new QComboBox;
    cb_mtp_->addItem(UI_T("auto — o engine decide no start"), UI_T("auto"));
    cb_mtp_->addItem(UI_T("on — forçada"), UI_T("on"));
    cb_mtp_->addItem(UI_T("off — desligada"), UI_T("off"));
    connect(cb_mtp_, &QComboBox::currentIndexChanged, this, &MainWindow::markDirty);
    speed_grid->addWidget(fieldBox(UI_T("qwen4_mtp_mode"), cb_mtp_,
        UI_T("camada de rascunho MTP: auto | on | off."),
        UI_T("O off grava também \"mtp\": false. Custa ~1 GB de VRAM, tirados do cache de "
                       "experts, e dá cerca de o dobro de palavras por segundo na placa que cabe o "
                       "modelo. Desligada, o engine ainda a adivinha pelo texto já escrito.")),
        0, 0);

    le_mtp_spec_ = numberField(UI_T("3"));
    speed_grid->addWidget(fieldBox(UI_T("qwen4_mtp_spec"), le_mtp_spec_,
        UI_T("tokens propostos por checagem (padrão 3)."),
        UI_T("O serve usa esta chave no start; o setup grava o K da placa (padrão 3). O "
                       "--suffix-draft pode crescer a janela de 2 em 2, até 8.")), 0, 1);

    le_parallel_ = numberField(UI_T("auto"));
    speed_grid->addWidget(fieldBox(UI_T("--parallel"), le_parallel_,
        UI_T("pedidos que decodificam juntos; cada vaga gasta VRAM."),
        UI_T("É o --batch/--slots do engine (1 = um por vez). O Strata não passa a flag "
                       "com o Loop ligado.")), 1, 0);

    le_port_ = numberField(UI_T("8080"));
    speed_grid->addWidget(fieldBox(UI_T("port"), le_port_,
        UI_T("porta local do servidor (8080 = padrão)."),
        UI_T("Chave port do run config; o motor a recebe como --port. 8080 é a porta da "
                       "servidor do modelo no Strata.")), 1, 1);

    auto* speed_v = static_cast<QVBoxLayout*>(speed_card->layout());
    speed_v->addLayout(speed_grid);

    // opções avançadas — recolhível
    auto* more_box = new QWidget;
    auto* more_v = new QVBoxLayout(more_box);
    more_v->setContentsMargins(0, 2, 0, 0);
    more_v->setSpacing(6);
    more_v->addWidget(hintLabel(UI_T(
        "Só preencha se souber o que a opção faz. Vazio = padrão do Strata.")));
    auto* more_grid = two_col_grid();

    le_drafting_ = new QLineEdit;
    le_drafting_->setPlaceholderText(UI_T("auto | mtp | dflash2 | off"));
    connect(le_drafting_, &QLineEdit::textChanged, this, &MainWindow::markDirty);
    more_grid->addWidget(fieldBox(UI_T("drafting"), le_drafting_,
        UI_T("qual drafter o motor usa: auto | mtp | dflash2 | off."),
        UI_T("A tela de Modelos e strata launch --drafting escrevem esta chave. Em Qwen4 o "
                       "desligamento efetivo vem de \"mtp\": false ou qwen4_mtp_mode = off.")), 0, 0);

    le_effort_ = new QLineEdit;
    le_effort_->setPlaceholderText(UI_T("off | low | high | xhigh"));
    connect(le_effort_, &QLineEdit::textChanged, this, &MainWindow::markDirty);
    more_grid->addWidget(fieldBox(UI_T("effort"), le_effort_,
        UI_T("nível de raciocínio: off | low | high | xhigh."),
        UI_T("high é o padrão do Qwen4; o template recebe “Reasoning effort is set to "
                       "<word>” e off também desliga o thinking.")), 0, 1);

    le_thinking_ = new QLineEdit;
    le_thinking_->setPlaceholderText(UI_T("on | off"));
    connect(le_thinking_, &QLineEdit::textChanged, this, &MainWindow::markDirty);
    more_grid->addWidget(fieldBox(UI_T("thinking"), le_thinking_,
        UI_T("ligar ou desligar o raciocínio: on | off."),
        UI_T("on = High, off = Off. O serve só o trata como escolha sua quando difere de "
                       "ui_thinking_written; para escolher o nível, use o effort.")), 1, 0);

    le_spec_ = numberField(UI_T("2"));
    more_grid->addWidget(fieldBox(UI_T("--spec"), le_spec_,
        UI_T("--spec gravado à mão nos argumentos."),
        UI_T("Com a camada de rascunho ligada o start a remove e escreve --spec "
                       "<qwen4_mtp_spec> (+ --spec-min-p); com ela desligada é este valor que vale "
                       "— e um pack nativo exige 2 ou mais.")), 1, 1);

    more_v->addLayout(more_grid);
    speed_v->addWidget(disclosureBtn(
        UI_T("Mostrar opções avançadas (rascunho, raciocínio, spec)"),
        UI_T("Ocultar opções avançadas"), more_box));
    speed_v->addWidget(more_box);

    // --- card: visão -------------------------------------------------------------
    QFrame* vision_card = card(body, UI_T("Visão"),
        UI_T("Leitor de imagens do modelo — desligar só deixa de carregá-lo."), nullptr);
    ck_vision_ = new QCheckBox(UI_T("aceitar imagens (multimodal)"));
    ck_vision_->setToolTip(UI_T(
        "Ligada, o Strata carrega o mmproj junto com o modelo e aceita fotos e prints no chat. "
        "Desligada, só texto — sobra mais VRAM para o contexto."));
    connect(ck_vision_, &QCheckBox::toggled, this, &MainWindow::markDirty);
    static_cast<QVBoxLayout*>(vision_card->layout())->addWidget(ck_vision_);

    // --- intro do catálogo + host das categorias ---------------------------------
    body->addWidget(hintLabel(UI_T(
        "Todas as demais opções do motor, por categoria — vazio = padrão do Strata (a flag nem é gravada).")));

    groups_card_ = new QFrame;
    groups_card_->setProperty("class", "groups-host");
    groups_layout_ = new QVBoxLayout(groups_card_);
    groups_layout_->setContentsMargins(0, 0, 0, 0);
    groups_layout_->setSpacing(12);
    body->addWidget(groups_card_);

    // --- card: comando gerado ------------------------------------------------------
    QFrame* cmd_card = card(body, UI_T("Comando gerado"),
        UI_T("A linha que “Carregar modelo” executa com os valores atuais da tela. "
                       "Esta prévia não grava nada: quem grava é o Salvar."), nullptr);
    auto* cmd_v = static_cast<QVBoxLayout*>(cmd_card->layout());

    auto code_head = [cmd_v](const QString& head_text, QPushButton*& copy_btn,
                             const QString& copy_what) {
        auto* head = new QHBoxLayout;
        auto* lab = new QLabel(head_text);
        lab->setProperty("class", "code-head");
        copy_btn = new QPushButton(copy_what);
        copy_btn->setProperty("class", "ghost");
        head->addWidget(lab);
        head->addStretch(1);
        head->addWidget(copy_btn);
        cmd_v->addLayout(head);
    };
    code_head(UI_T("strata serve"), btn_copy_cmd_, UI_T("Copiar comando"));
    cmd_line_ = logBox(2);
    cmd_line_->setPlainText(UI_T("—"));
    cmd_v->addWidget(cmd_line_);

    code_head(UI_T("args do motor"), btn_copy_args_, UI_T("Copiar args"));
    cmd_args_ = logBox(2);
    cmd_args_->setPlainText(UI_T("—"));
    cmd_v->addWidget(cmd_args_);

    connect(btn_copy_cmd_, &QPushButton::clicked, this,
            [this] { copyText(cmd_line_->toPlainText(), UI_T("comando")); });
    connect(btn_copy_args_, &QPushButton::clicked, this,
            [this] { copyText(cmd_args_->toPlainText(), UI_T("args")); });

    auto* cmd_row = new QHBoxLayout;
    cmd_row->setSpacing(8);
    btn_preview_ = new QPushButton(UI_T("Atualizar prévia"));
    connect(btn_preview_, &QPushButton::clicked, this, &MainWindow::refreshPreview);
    btn_defaults_ = new QPushButton(UI_T("Limpar campos (padrão do Strata)"));
    btn_defaults_->setProperty("class", "ghost");
    connect(btn_defaults_, &QPushButton::clicked, this, &MainWindow::clearFields);
    cmd_note_ = new QLabel;
    cmd_note_->setProperty("class", "hint");
    cmd_note_->setWordWrap(true);
    cmd_row->addWidget(btn_preview_);
    cmd_row->addWidget(btn_defaults_);
    cmd_row->addWidget(cmd_note_, 1);
    cmd_v->addLayout(cmd_row);

    // --- card: perfis desta tela ----------------------------------------------------
    QFrame* prof_card = card(body, UI_T("Perfis desta tela"),
        UI_T("Guardam os valores do formulário para reaplicar em qualquer modelo — só "
                       "vão para o modelo quando você clicar em Salvar."), nullptr);
    auto* prof_v = static_cast<QVBoxLayout*>(prof_card->layout());

    auto* prof_row = new QHBoxLayout;
    prof_row->setSpacing(8);
    profile_combo_ = new QComboBox;
    profile_combo_->addItem(UI_T("(nenhum perfil salvo)"));
    profile_combo_->setItemData(0, QString());
    btn_profile_load_ = new QPushButton(UI_T("Carregar no formulário"));
    connect(btn_profile_load_, &QPushButton::clicked, this, &MainWindow::loadProfileFromList);
    btn_profile_delete_ = new QPushButton(UI_T("Apagar perfil"));
    btn_profile_delete_->setProperty("class", "ghost");
    connect(btn_profile_delete_, &QPushButton::clicked, this, &MainWindow::deleteProfile);
    prof_row->addWidget(profile_combo_, 1);
    prof_row->addWidget(btn_profile_load_);
    prof_row->addWidget(btn_profile_delete_);
    prof_v->addLayout(prof_row);

    auto* prof_save_row = new QHBoxLayout;
    prof_save_row->setSpacing(8);
    profile_name_ = new QLineEdit;
    profile_name_->setPlaceholderText(UI_T("nome do perfil"));
    profile_name_->setMaximumWidth(320);
    btn_profile_save_ = new QPushButton(UI_T("Salvar como perfil"));
    connect(btn_profile_save_, &QPushButton::clicked, this, &MainWindow::saveProfile);
    prof_save_row->addWidget(profile_name_);
    prof_save_row->addWidget(btn_profile_save_);
    prof_save_row->addStretch(1);
    prof_v->addLayout(prof_save_row);

    profile_note_ = new QLabel;
    profile_note_->setProperty("class", "hint");
    profile_note_->setWordWrap(true);
    prof_v->addWidget(profile_note_);

    // --- card: manutenção --------------------------------------------------------------
    QFrame* maint_card = card(body, UI_T("Manutenção"),
        UI_T("Vale para qualquer modelo da lista. Restaurar e remover mexem só no run "
                       "config; apagar o módulo também apaga os pesos deste modelo."), nullptr);
    auto* maint_v = static_cast<QVBoxLayout*>(maint_card->layout());
    auto* maint_grid = new QGridLayout;
    maint_grid->setSpacing(10);
    maint_grid->setColumnStretch(0, 1);
    maint_grid->setColumnStretch(1, 1);
    maint_grid->setColumnStretch(2, 1);

    // mini-card: restaurar ajustes
    auto* reset_box = new QFrame;
    reset_box->setProperty("class", "mini-card");
    auto* reset_v = new QVBoxLayout(reset_box);
    reset_v->setContentsMargins(12, 10, 12, 12);
    reset_v->setSpacing(5);
    auto* reset_title = new QLabel(UI_T("Restaurar ajustes"));
    reset_title->setProperty("class", "field-name");
    reset_title->setToolTip(UI_T(
        "Copia o backup mais antigo por cima do run config atual; o estado de agora é guardado "
        "num backup novo antes de mexer. Nada é apagado."));
    reset_v->addWidget(reset_title);
    reset_note_ = new QLabel(UI_T("Backups disponíveis: —"));
    reset_note_->setProperty("class", "hint");
    reset_note_->setWordWrap(true);
    reset_v->addWidget(reset_note_);
    reset_v->addStretch(1);
    btn_reset_ = new QPushButton(UI_T("Restaurar ajustes"));
    btn_reset_->setEnabled(false);
    connect(btn_reset_, &QPushButton::clicked, this, &MainWindow::destructiveRestore);
    auto* reset_row = new QHBoxLayout;
    reset_row->addWidget(btn_reset_);
    reset_row->addStretch(1);
    reset_v->addLayout(reset_row);
    maint_grid->addWidget(reset_box, 0, 0);

    // mini-card: remover da lista
    auto* remove_box = new QFrame;
    remove_box->setProperty("class", "mini-card");
    auto* remove_v = new QVBoxLayout(remove_box);
    remove_v->setContentsMargins(12, 10, 12, 12);
    remove_v->setSpacing(5);
    auto* remove_title = new QLabel(UI_T("Remover da lista"));
    remove_title->setProperty("class", "field-name");
    remove_title->setToolTip(UI_T(
        "O run config vai para “Fora da lista” (volta com Restaurar) e os pesos ficam no disco. "
        "A caixinha dentro da confirmação é que apaga também os pesos."));
    remove_v->addWidget(remove_title);
    remove_note_ = new QLabel(UI_T("Guarda o run config; os pesos continuam no disco."));
    remove_note_->setProperty("class", "hint");
    remove_note_->setWordWrap(true);
    remove_v->addWidget(remove_note_);
    remove_v->addStretch(1);
    btn_remove_ = new QPushButton(UI_T("Remover modelo…"));
    btn_remove_->setProperty("class", "danger");
    btn_remove_->setEnabled(false);
    connect(btn_remove_, &QPushButton::clicked, this, [this, selected_model] {
        QJsonObject m = selected_model();
        if (!m.isEmpty()) openModelDialog(m);
    });
    auto* remove_row = new QHBoxLayout;
    remove_row->addWidget(btn_remove_);
    remove_row->addStretch(1);
    remove_v->addLayout(remove_row);
    maint_grid->addWidget(remove_box, 0, 1);

    // mini-card: reset profundo
    auto* deep_box = new QFrame;
    deep_box->setProperty("class", "mini-card");
    auto* deep_v = new QVBoxLayout(deep_box);
    deep_v->setContentsMargins(12, 10, 12, 12);
    deep_v->setSpacing(5);
    auto* deep_title = new QLabel(UI_T("Reset profundo"));
    deep_title->setProperty("class", "field-name");
    deep_title->setToolTip(UI_T(
        "strata models reset apaga o run config (guardando um .reset-<data>.bak) e o modelo sai da "
        "lista até ser preparado de novo por strata launch. Os pesos em disco continuam lá. "
        "Prefira “Restaurar ajustes”."));
    deep_v->addWidget(deep_title);
    auto* deep_note = hintLabel(UI_T("Recomeça do zero: apaga o run config, não os pesos."));
    deep_note->setWordWrap(true);
    deep_v->addWidget(deep_note);
    deep_v->addStretch(1);
    btn_deep_ = new QPushButton(UI_T("Reset profundo…"));
    btn_deep_->setProperty("class", "ghost");
    connect(btn_deep_, &QPushButton::clicked, this, &MainWindow::destructiveDeep);
    auto* deep_row = new QHBoxLayout;
    deep_row->addWidget(btn_deep_);
    deep_row->addStretch(1);
    deep_v->addLayout(deep_row);
    maint_grid->addWidget(deep_box, 0, 2);

    maint_v->addLayout(maint_grid);

    // fora da lista (run configs guardados)
    removed_wrap_ = new QFrame;
    removed_wrap_->hide();
    auto* removed_v = new QVBoxLayout(removed_wrap_);
    removed_v->setContentsMargins(0, 6, 0, 0);
    removed_v->setSpacing(6);
    auto* removed_title = new QLabel(
        UI_T("Fora da lista · run config guardado no disco"));
    removed_title->setProperty("class", "engine-fam");
    removed_v->addWidget(removed_title);
    removed_layout_ = new QVBoxLayout;
    removed_layout_->setSpacing(6);
    removed_v->addLayout(removed_layout_);
    removed_v->addWidget(hintLabel(UI_T(
        "Esses modelos voltam com “Restaurar”; tirar da lista nunca toca nos pesos.")));
    maint_v->addWidget(removed_wrap_);

    return scroll;
}

// ---------------------------------------------------------------- view: adicionar

QWidget* MainWindow::buildAddView() {
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(2, 12, 12, 16);
    v->setSpacing(12);

    auto* callout = new QLabel(UI_T(
        "<b>São três passos:</b> apontar os pesos, conferir os dados e preparar o registro. "
        "A preparação roda em segundo plano e não mexe nos modelos atuais."));
    callout->setProperty("class", "callout");
    callout->setTextFormat(Qt::RichText);
    callout->setWordWrap(true);
    v->addWidget(callout);

    // --- passo 1: aponte os pesos ---
    QFrame* step1 = card(v, UI_T("1 · Aponte os pesos"),
        UI_T("Cole a pasta com os arquivos .gguf (ou o primeiro arquivo da série) e "
                       "verifique. É só leitura: nada é copiado nem renomeado."), nullptr);
    auto* step1_v = static_cast<QVBoxLayout*>(step1->layout());
    auto* path_row = new QHBoxLayout;
    path_row->setSpacing(8);
    le_path_ = new QLineEdit;
    le_path_->setPlaceholderText(UI_T("/home/dracanx/modelos/meu-modelo"));
    btn_check_ = new QPushButton(UI_T("Verificar arquivos"));
    btn_check_->setToolTip(UI_T(
        "O strata scan lê os cabeçalhos e diz qual papel cada arquivo tem (shard1, shard2, mmproj…)"));
    connect(btn_check_, &QPushButton::clicked, this, &MainWindow::checkPath);
    path_row->addWidget(le_path_, 1);
    path_row->addWidget(btn_check_);
    step1_v->addLayout(path_row);
    check_out_ = logBox(8);
    check_out_->hide();
    step1_v->addWidget(check_out_);

    // --- passo 2: confira os dados ---
    QFrame* step2 = card(v, UI_T("2 · Confira os dados"),
        UI_T("A verificação já preencheu família e variante — normalmente você não "
                       "precisa mexer. O nome exibido é seu e é obrigatório."), nullptr);
    auto* step2_v = static_cast<QVBoxLayout*>(step2->layout());
    auto* form_grid = new QGridLayout;
    form_grid->setSpacing(16);
    form_grid->setColumnStretch(0, 1);
    form_grid->setColumnStretch(1, 1);

    a_family_ = new QLineEdit;
    a_family_->setPlaceholderText(UI_T("qwen4-35b-a3b"));
    form_grid->addWidget(fieldBox(UI_T("família *"), a_family_,
        UI_T("o id interno da família, como em strata models list."),
        UI_T("Ex.: qwen4-35b-a3b, qwen, hy4-flash. Não use o nome de exibição "
                       "(“Qwen4 35B-A3B”): o CLI não o reconhece.")), 0, 0);

    a_model_ = new QLineEdit;
    a_model_->setPlaceholderText(UI_T("UD-Q4_K_XL"));
    form_grid->addWidget(fieldBox(UI_T("variante / quantização *"), a_model_,
        UI_T("a variante dentro da família, ex.: UD-Q4_K_XL."), QString()), 0, 1);

    a_label_ = new QLineEdit;
    a_label_->setPlaceholderText(UI_T("Qwen4-abliterado-Q4"));
    form_grid->addWidget(fieldBox(UI_T("nome exibido *"), a_label_,
        UI_T("a etiqueta curta que aparece na lista e na interface do Strata."),
        UI_T("É ele que dá ao build um run config próprio, sem tocar no do modelo "
                       "oficial.")), 1, 0);

    a_context_ = numberField(UI_T("padrão do modelo"));
    form_grid->addWidget(fieldBox(UI_T("contexto (opcional)"), a_context_,
        UI_T("pode deixar vazio: usa o padrão do modelo e você ajusta depois."),
        QString()), 1, 1);

    step2_v->addLayout(form_grid);

    a_vision_ = new QCheckBox(UI_T("os arquivos incluem leitor de imagens"));
    a_vision_->setChecked(true);
    a_vision_->setToolTip(UI_T(
        "Marque se a pasta traz o mmproj: o Strata o registra como parte do build."));
    step2_v->addWidget(a_vision_);

    // --- passo 3: preparar e registrar ---
    QFrame* step3 = card(v, UI_T("3 · Prepare e registre"),
        UI_T("O Strata confere os arquivos, prepara os dados de runtime (pode ocupar "
                       "dezenas de GB) e grava um run config só deste build. Nada é iniciado."),
        nullptr);
    auto* step3_v = static_cast<QVBoxLayout*>(step3->layout());
    auto* install_row = new QHBoxLayout;
    install_row->setSpacing(8);
    btn_install_ = new QPushButton(UI_T("Preparar e registrar"));
    btn_install_->setProperty("class", "primary");
    btn_install_->setToolTip(UI_T(
        "1. O Strata confere arquitetura, tokenizer e integridade dos shards (strata scan).\n"
        "2. Prepara os dados de runtime (pack) — pode ocupar dezenas de GB e demorar.\n"
        "3. Grava um run config só deste build (strata-…-custom-<nome>.json) e o modelo aparece "
        "na lista à esquerda.\n"
        "4. Nada é iniciado: é o strata install --no-start, que só grava as configurações."));
    connect(btn_install_, &QPushButton::clicked, this, &MainWindow::installModel);
    install_row->addWidget(btn_install_);
    install_row->addWidget(hintLabel(UI_T(
        "roda em segundo plano; o progresso aparece no cartão abaixo.")), 1);
    step3_v->addLayout(install_row);

    // --- progresso (também usado pela atualização de motor) ---
    QFrame* progress = card(v, UI_T("Progresso"),
        UI_T("Acompanhe aqui a preparação de modelos e a atualização de motor."),
        &job_state_);
    job_state_->setText(UI_T("parado"));
    job_out_ = logBox(12);
    job_out_->setPlainText(UI_T("Nenhuma tarefa em execução."));
    static_cast<QVBoxLayout*>(progress->layout())->addWidget(job_out_);

    scroll->setWidget(page);
    return scroll;
}

// ---------------------------------------------------------------- view: servidor & acesso

QWidget* MainWindow::buildServerView() {
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(2, 12, 12, 16);
    v->setSpacing(12);

    auto* callout = new QLabel(UI_T(
        "<b>Opções globais:</b> valem para todos os modelos — ficam no settings.json e no "
        "estado do Strata."));
    callout->setProperty("class", "callout");
    callout->setTextFormat(Qt::RichText);
    callout->setWordWrap(true);
    v->addWidget(callout);

    // --- card: onde ficam os arquivos ---
    QFrame* dir_card = card(v, UI_T("Onde ficam os arquivos"), nullptr);
    auto* dir_v = static_cast<QVBoxLayout*>(dir_card->layout());
    g_data_dir_ = new QLineEdit;
    g_data_dir_->setPlaceholderText(UI_T("/home/dracanx/Documentos/Strata"));
    dir_v->addWidget(fieldBox(UI_T("pasta de dados (data_dir)"), g_data_dir_,
        UI_T("onde o Strata guarda modelos, packs e caches."),
        UI_T("Mudar aqui não move o que já existe — apenas indica o novo local "
                       "para o futuro.")));

    // arquivo de settings + instalações (mini-card informativo)
    global_info_card_ = new QFrame;
    global_info_card_->setProperty("class", "mini-card");
    global_info_grid_ = new QGridLayout;
    global_info_grid_->setSpacing(4);
    global_info_grid_->setColumnStretch(1, 1);
    auto* global_info_v = new QVBoxLayout(global_info_card_);
    global_info_v->setContentsMargins(10, 8, 10, 8);
    global_info_v->addLayout(global_info_grid_);
    dir_v->addWidget(global_info_card_);

    // --- card: acesso e segurança ---
    QFrame* key_card = card(v, UI_T("Quem pode usar o motor"),
        UI_T("Chave de API e acesso pela rede ao servidor dos modelos."), nullptr);
    auto* key_v = static_cast<QVBoxLayout*>(key_card->layout());
    g_api_key_ = new QLineEdit;
    g_api_key_->setEchoMode(QLineEdit::Password);
    g_api_key_->setPlaceholderText(UI_T("deixe em branco para não exigir chave"));
    key_v->addWidget(fieldBox(UI_T("chave de API"), g_api_key_,
        UI_T("se preenchida, toda chamada precisa enviar esta chave."),
        UI_T("Em branco = aberto para quem tem acesso à máquina.")));
    g_other_devices_ = new QCheckBox(
        UI_T("aceitar conexões de outros dispositivos da rede"));
    g_other_devices_->setToolTip(UI_T(
        "Use só em rede confiável, e de preferência junto com uma chave de API."));
    key_v->addWidget(g_other_devices_);

    auto* global_row = new QHBoxLayout;
    global_row->setSpacing(8);
    btn_save_global_ = new QPushButton(UI_T("Salvar"));
    btn_save_global_->setProperty("class", "primary");
    connect(btn_save_global_, &QPushButton::clicked, this, &MainWindow::saveGlobal);
    global_state_ = new QLabel;
    global_state_->setProperty("class", "hint");
    global_row->addWidget(btn_save_global_);
    global_row->addWidget(global_state_, 1);
    key_v->addLayout(global_row);

    // --- card: motores (engine) ---
    QFrame* engine_card = card(v, UI_T("Motores (engine)"), QString(), &engine_total_);
    auto* engine_v = static_cast<QVBoxLayout*>(engine_card->layout());
    auto* engine_hint = hintLabel(UI_T(
        "O motor é o programa que executa os modelos (~1 GB cada). Remover da lista só o tira "
        "da lista — a pasta continua no disco e volta com Restaurar."));
    engine_hint->setToolTip(UI_T(
        "Cada motor mora em components/engine/<versão> e, nos modelos de outra forma, em "
        "components/shapes/<forma>/engine/<versão>. A caixinha “excluir o módulo”, na remoção, é "
        "que apaga a pasta de verdade. Em nenhum dos casos modelos, pesos ou ajustes são tocados."));
    engine_v->addWidget(engine_hint);

    engine_list_card_ = new QFrame;
    engine_list_card_->setProperty("class", "engine-list");
    engine_list_layout_ = new QVBoxLayout(engine_list_card_);
    engine_list_layout_->setContentsMargins(0, 0, 0, 0);
    engine_list_layout_->setSpacing(6);
    engine_list_layout_->addWidget(hintLabel(UI_T(
        "Lendo os motores instalados…")));
    engine_v->addWidget(engine_list_card_);

    auto* engine_row = new QHBoxLayout;
    engine_row->setSpacing(8);
    btn_engine_update_ = new QPushButton(UI_T("Atualizar / reinstalar motor"));
    btn_engine_update_->setProperty("class", "ghost");
    btn_engine_update_->setToolTip(UI_T(
        "strata components update: atualiza ou reinstala os motores (roda em segundo plano)"));
    connect(btn_engine_update_, &QPushButton::clicked, this, &MainWindow::engineUpdate);
    btn_engine_reload_ = new QPushButton(UI_T("Recarregar lista"));
    btn_engine_reload_->setProperty("class", "ghost");
    btn_engine_reload_->setToolTip(UI_T("Relê a lista de motores no disco"));
    connect(btn_engine_reload_, &QPushButton::clicked, this, &MainWindow::reloadEngines);
    engine_state_ = new QLabel;
    engine_state_->setProperty("class", "hint");
    engine_row->addWidget(btn_engine_update_);
    engine_row->addWidget(btn_engine_reload_);
    engine_row->addWidget(engine_state_, 1);
    engine_v->addLayout(engine_row);

    engine_removed_wrap_ = new QFrame;
    engine_removed_wrap_->hide();
    auto* er_v = new QVBoxLayout(engine_removed_wrap_);
    er_v->setContentsMargins(0, 6, 0, 0);
    er_v->setSpacing(6);
    auto* er_title = new QLabel(UI_T("Fora da lista · arquivos mantidos no disco"));
    er_title->setProperty("class", "engine-fam");
    er_v->addWidget(er_title);
    engine_removed_layout_ = new QVBoxLayout;
    engine_removed_layout_->setSpacing(6);
    er_v->addLayout(engine_removed_layout_);
    engine_v->addWidget(engine_removed_wrap_);

    auto* engine_note = hintLabel(UI_T(
        "Tirar o motor em uso da lista não apaga nada, mas o Strata fica sem motor até restaurar "
        "ou rodar “Atualizar / reinstalar motor”."));
    engine_note->setToolTip(UI_T(
        "O motor em uso é o padrão do aplicativo. Para apagar o motor em uso é preciso digitar "
        "a versão dele na confirmação."));
    engine_v->addWidget(engine_note);

    // --- card: abrir o chat ---
    QFrame* after_card = card(v, UI_T("Abrir o chat"),
        UI_T("Com o modelo carregado, o chat fica na interface do próprio Strata:"),
        nullptr);
    auto* after_v = static_cast<QVBoxLayout*>(after_card->layout());
    btn_engine_link_ = new QPushButton(UI_T("abrir a interface do Strata ↗"));
    btn_engine_link_->setProperty("class", "ghost");
    btn_engine_link_->setProperty("port", 8080);
    connect(btn_engine_link_, &QPushButton::clicked, this, [this] {
        openUrl(QUrl(UI_T("http://127.0.0.1:%1/")
                         .arg(btn_engine_link_->property("port").toInt())));
    });
    auto* link_row = new QHBoxLayout;
    link_row->addWidget(btn_engine_link_);
    link_row->addStretch(1);
    after_v->addLayout(link_row);

    scroll->setWidget(page);
    return scroll;
}

// ---------------------------------------------------------------- view: diagnóstico

QWidget* MainWindow::buildDiagView() {
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(2, 12, 12, 16);
    v->setSpacing(12);

    auto* callout = new QLabel(UI_T(
        "<b>Verificações de só leitura:</b> componentes instalados, drivers e o modelo "
        "selecionado — útil quando algo não inicia."));
    callout->setProperty("class", "callout");
    callout->setTextFormat(Qt::RichText);
    callout->setWordWrap(true);
    v->addWidget(callout);

    QFrame* diag_card = card(v, UI_T("Verificação do ambiente"), nullptr);
    auto* diag_v = static_cast<QVBoxLayout*>(diag_card->layout());
    auto* diag_row = new QHBoxLayout;
    diag_row->setSpacing(8);
    btn_doctor_ = new QPushButton(UI_T("Rodar diagnóstico"));
    btn_doctor_->setProperty("class", "primary");
    btn_doctor_->setToolTip(UI_T(
        "strata doctor: confere componentes, drivers e o modelo selecionado. Nada é alterado."));
    connect(btn_doctor_, &QPushButton::clicked, this, &MainWindow::doctor);
    btn_logs_ = new QPushButton(UI_T("Ver últimas linhas do log"));
    btn_logs_->setProperty("class", "ghost");
    connect(btn_logs_, &QPushButton::clicked, this, &MainWindow::logs);
    diag_row->addWidget(btn_doctor_);
    diag_row->addWidget(btn_logs_);
    diag_row->addStretch(1);
    diag_v->addLayout(diag_row);

    diag_out_ = logBox(24);
    diag_out_->setPlainText(UI_T("Sem diagnóstico executado."));
    diag_v->addWidget(diag_out_);

    diag_v->addWidget(hintLabel(UI_T(
        "Itens marcados como info são apenas aviso. Problemas reais aparecem como warning ou "
        "error, com a ação sugerida na mensagem.")));

    return page;
}

// ---------------------------------------------------------------- view: sobre

QWidget* MainWindow::buildAboutView() {
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(2, 12, 12, 16);
    v->setSpacing(12);

    // cartão discreto: o que o programa é e quem o escreveu
    QFrame* about = card(v, UI_T("Sobre o StrataUI"), QString());
    auto* av = static_cast<QVBoxLayout*>(about->layout());

    av->addWidget(hintLabel(UI_T(
        "Programa dedicado: ajusta os run configs e controla os motores do Strata "
        "falando direto com o comando strata e com os arquivos em disco — sem navegador.")));

    av->addWidget(hairline());

    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    row->addWidget(hintLabel(UI_T("Desenvolvido por")));
    auto* dev = new QLabel(UI_T("DracanX"));
    dev->setProperty("class", "engine-name");   // semibold claro, sem cores de destaque
    row->addWidget(dev);
    row->addStretch(1);
    av->addLayout(row);

    v->addWidget(about);
    v->addStretch(1);
    return page;
}

// ---------------------------------------------------------------- eventos

void MainWindow::showEvent(QShowEvent* e) {
    QMainWindow::showEvent(e);
    resumePolling();
}

void MainWindow::hideEvent(QHideEvent* e) {
    QMainWindow::hideEvent(e);
    serve_timer_->stop();
    job_timer_->stop();
}

void MainWindow::changeEvent(QEvent* e) {
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::WindowStateChange) {
        if (isMinimized()) {
            serve_timer_->stop();
            job_timer_->stop();
        } else {
            resumePolling();
        }
    }
}

void MainWindow::resumePolling() {
    // retoma o acompanhamento só do que realmente está em andamento
    if (serve_.value("running").toBool(false) && !serve_timer_->isActive()) {
        serve_timer_->start();
        refreshServe();
    }
    if (job_.value("running").toBool(false) && !job_timer_->isActive()) job_timer_->start();
}