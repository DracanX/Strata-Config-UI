// main.cpp — ponto de entrada do StrataUI em Qt6.
//
// Uso:
//   strataui-qt                abre a janela normalmente
//   strataui-qt --shot <arq>   renderiza offscreen e grava uma captura em <arq>
//                              (útil para testes sem servidor X/Wayland)
//   strataui-qt --shot <arq> <aba> <pct>
//                              como acima, trocando de aba e rolando a página
//
// Build (a partir da raiz do projeto):
//   cmake -S qt -B build-qt && cmake --build build-qt -j
#include "mainwindow.hpp"
#include "strata.hpp"
#include "style.hpp"
#include "api.hpp"
#include "i18n.hpp"

#include <QApplication>
#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QFileInfo>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QPolygonF>
#include <QScrollBar>
#include <QScrollArea>
#include <QStackedWidget>
#include <QString>
#include <QTabWidget>
#include <QThread>
#include <QTimer>

#include <functional>
#include <cstdio>
#include <cstdlib>

namespace {

// O QSS referencia {{CHECK}} e {{ARROW}} como url() de imagem. Aqui os dois
// indicadores são desenhados com QPainter e gravados em PNG numa pasta temporária;
// os placeholders viram o caminho absoluto dos arquivos.
QPixmap make_check_pixmap() {
    QPixmap pix(17, 17);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    QPen pen(QColor("#0c1418"));  // traço escuro sobre o fundo de acento
    pen.setWidthF(2.2);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    QPolygonF check;
    check << QPointF(4.2, 8.8) << QPointF(7.2, 11.8) << QPointF(12.8, 5.4);
    p.drawPolyline(check);
    return pix;
}

QPixmap make_arrow_pixmap() {
    QPixmap pix(10, 6);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    QPen pen(QColor("#9aa1a7"));
    pen.setWidthF(1.6);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    QPolygonF arrow;
    arrow << QPointF(1.5, 1.5) << QPointF(5.0, 4.5) << QPointF(8.5, 1.5);
    p.drawPolyline(arrow);
    return pix;
}

}  // namespace

int main(int argc, char** argv) {
    // observa: QCoreApplication::arguments() só fica preenchido depois de criar o
    // QApplication, então os argumentos são lidos direto do argv aqui.
    QString shot;
    int tab = -1;
    int scroll_pct = -1;
    for (int i = 1; i < argc; ++i) {
        if (QString(argv[i]) == QLatin1String("--shot") && i + 1 < argc) {
            shot = QString(argv[++i]);
            if (i + 1 < argc) tab = QString(argv[++i]).toInt();       // índice da aba (opcional)
            if (i + 1 < argc) scroll_pct = QString(argv[++i]).toInt(); // rolagem % (opcional)
            break;
        }
    }

    if (!shot.isEmpty()) qputenv("QT_QPA_PLATFORM", "offscreen");

    QApplication app(argc, argv);
    app.setApplicationName("StrataUI");
    app.setApplicationDisplayName("Strata");
    app.setOrganizationName("strata");
    {
        QString qss = QString::fromUtf8(app_style::qss);
        QDir dir(QDir::tempPath() + "/strataui-icons");
        dir.mkpath(".");
        const QString check_path = dir.absoluteFilePath("check.png");
        const QString arrow_path = dir.absoluteFilePath("arrow.png");
        make_check_pixmap().save(check_path);
        make_arrow_pixmap().save(arrow_path);
        qss.replace(QStringLiteral("{{CHECK}}"), QFileInfo(check_path).filePath());
        qss.replace(QStringLiteral("{{ARROW}}"), QFileInfo(arrow_path).filePath());
        app.setStyleSheet(qss);
    }

    // adota um motor que tenha sobrado rodando de uma execução anterior
    // (lê .runtime/serve.json e marca o processo como adotado)
    strata::serve_init();


    // idioma salvo no settings global é aplicado antes de a UI ser montada
    i18n::set(api::ui_language() == "en" ? 1 : 0);
    MainWindow win;
    win.show();
    win.bootstrap();

    // O timer precisa viver até o fim do main (declarado fora do if), senão é
    // destruído antes do app.exec() e nunca dispara.
    QTimer shot_timer;
    if (!shot.isEmpty()) {
        // espera o primeiro loadState() terminar (pode demorar com cache frio
        // do SO) e só então estabiliza a geometria e renderiza a captura.
        shot_timer.setSingleShot(true);
        QObject::connect(&shot_timer, &QTimer::timeout, &app,
                         [&app, &win, shot, tab, scroll_pct] {
            QElapsedTimer ready;
            ready.start();
            while (!win.stateLoaded() && ready.elapsed() < 8000) {
                QApplication::processEvents();
                QThread::msleep(10);
            }
            // espera a geometria da janela estabilizar (o layout redimensiona
            // a janela depois que o bootstrap preenche o conteúdo); sem isso a
            // captura pode sair antes do resize e gravar uma janela menor.
            QElapsedTimer geo;
            geo.start();
            QSize last_size = win.size();
            while (geo.elapsed() < 500) {
                QApplication::processEvents();
                if (geo.elapsed() > 200 && win.size() == last_size) break;
                last_size = win.size();
                QThread::msleep(20);
            }
            if (tab >= 0)
                if (QTabWidget* t = win.findChild<QTabWidget*>())
                    t->setCurrentIndex(tab);
            if (scroll_pct >= 0) {
                // rola a página da aba atual (findChildren não garante a ordem)
                if (QTabWidget* t = win.findChild<QTabWidget*>())
                    if (QWidget* page = t->widget(t->currentIndex()))
                        // a página da aba É o QScrollArea (não um descendente dele)
                        if (QScrollArea* sa = qobject_cast<QScrollArea*>(page)) {
                            QScrollBar* bar = sa->verticalScrollBar();
                            bar->setValue(bar->maximum() * scroll_pct / 100);
                        }
            }
            // segunda passada: troca de aba / scroll invalida pinturas; sem
            // este loop o grab pode sair antes de a janela se repintar por
            // completo (chrome apagado, cartões pela metade).
            QElapsedTimer settle;
            settle.start();
            while (settle.elapsed() < 400) {
                QApplication::processEvents();
                QThread::msleep(10);
            }
            win.repaint();
            // sondagem opcional (STRATA_PROBE=1): despeja a geometria da árvore
            if (qEnvironmentVariableIsSet("STRATA_PROBE")) {
                std::function<void(QWidget*, int)> dump2 = [&](QWidget* w, int depth) {
                    if (depth > 13) return;
                    QString extra;
                    if (auto* l = qobject_cast<QLabel*>(w))
                        extra = QStringLiteral(" text=") + l->text().left(40);
            else if (auto* b = qobject_cast<QPushButton*>(w))
                extra = QStringLiteral(" text=") + b->text().left(40);
            else if (auto* p = qobject_cast<QPlainTextEdit*>(w)) {
                QString t = p->toPlainText().left(400);
                t.replace(QLatin1Char('\n'), QStringLiteral(" \\n "));
                extra = QStringLiteral(" plain=") + t;
            }
                    const QPoint pos = w->mapTo(&win, QPoint(0, 0));
                    std::fprintf(stderr, "PROBE %*s%s#%s vis=%d geo=(%d,%d %dx%d) winpos=(%d,%d)%s\n",
                                 depth * 2, "", w->metaObject()->className(),
                                 qUtf8Printable(w->objectName()), int(w->isVisible()),
                                 w->geometry().x(), w->geometry().y(),
                                 w->geometry().width(), w->geometry().height(),
                                 pos.x(), pos.y(), qUtf8Printable(extra));
                    for (QWidget* c : w->findChildren<QWidget*>())
                        if (c->parent() == w) dump2(c, depth + 1);
                };
                if (QTabWidget* t = win.findChild<QTabWidget*>())
                    if (QWidget* page = t->widget(t->currentIndex()))
                        if (QScrollArea* sa = qobject_cast<QScrollArea*>(page)) {
                            std::fprintf(stderr, "PROBE scroll value=%d max=%d viewport=%dx%d@(%d,%d) contents=%dx%d\n",
                                         sa->verticalScrollBar()->value(),
                                         sa->verticalScrollBar()->maximum(),
                                         sa->viewport()->width(), sa->viewport()->height(),
                                         sa->viewport()->mapTo(&win, QPoint(0, 0)).x(),
                                         sa->viewport()->mapTo(&win, QPoint(0, 0)).y(),
                                         sa->widget()->width(), sa->widget()->height());
                            dump2(sa, 0);
                        }
                // diagnóstico definitivo: qual aba está ativa e onde vive o cartão de serve
                if (QTabWidget* t = win.findChild<QTabWidget*>()) {
                    std::fprintf(stderr, "PROBE TABINFO cur=%d text=%s n=%d\n",
                                 t->currentIndex(), qUtf8Printable(t->tabText(t->currentIndex())), t->count());
                    for (int i = 0; i < t->count(); ++i)
                        std::fprintf(stderr, "PROBE TAB %d vis=%d: %s\n", i,
                                     int(t->widget(i)->isVisible()), qUtf8Printable(t->tabText(i)));
                }
                for (QLabel* l : win.findChildren<QLabel*>()) {
                    const QString tx = l->text();
                    if (tx == QLatin1String("no ar") || tx.contains(QLatin1String("Executar o modelo"))
                        || tx.contains(QLatin1String("no ar em"))) {
                        QString chain;
                        int page_idx = -1;
                        for (QWidget* p = l->parentWidget(); p; p = p->parentWidget()) {
                            chain += QStringLiteral(" <- ") + p->metaObject()->className()
                                     + (p->objectName().isEmpty() ? QString() : QStringLiteral("#") + p->objectName());
                            if (auto* sw = qobject_cast<QStackedWidget*>(p->parent()))
                                page_idx = sw->indexOf(p);
                        }
                        const QPoint pos = l->mapTo(&win, QPoint(0, 0));
                        std::fprintf(stderr, "PROBE SERVECARD text=%s vis=%d page=%d winpos=(%d,%d)%s\n",
                                     qUtf8Printable(tx.left(30)), int(l->isVisible()), page_idx,
                                     pos.x(), pos.y(), qUtf8Printable(chain));
                    }
                }
                for (QPlainTextEdit* e : win.findChildren<QPlainTextEdit*>()) {
                    QString t = e->toPlainText().left(300);
                    t.replace(QLatin1Char('\n'), QStringLiteral(" \\n "));
                    std::fprintf(stderr, "PROBE LOGBOX logbox=%d chars=%d vis=%d: %s\n",
                                 e->property("logbox").toBool() ? 1 : 0,
                                 int(e->toPlainText().size()), int(e->isVisible()),
                                 qUtf8Printable(t));
                }
            }
            // a plataforma offscreen não garante que todas as regiões do
            // backing store sejam repintadas após troca de aba/scroll: pixels
            // de um estado anterior podem sobreviver misturados ao atual. Um
            // repaint() em cada widget força o store a refletir só o estado
            // vivo da árvore antes do grab().
            for (QWidget* w : win.findChildren<QWidget*>())
                w->repaint();
            QApplication::processEvents();
            win.repaint();
            QPixmap pix = win.grab();
            if (!pix.save(shot))
                qWarning("não foi possível gravar a captura em %s", qUtf8Printable(shot));
            QMetaObject::invokeMethod(&app, &QApplication::quit);
        });
        // atraso curto apenas para o show() assentar; a espera real pelo
        // conteúdo acontece dentro do lambda (win.stateLoaded()).
        shot_timer.start(150);
    }

    return app.exec();
}