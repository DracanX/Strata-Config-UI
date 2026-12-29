// mainwindow.hpp — janela principal do StrataUI em Qt6 Widgets.
// Reutiliza a camada de domínio (strata:: / api::) diretamente, sem HTTP.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QMainWindow>

#include <QHash>

class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTimer;
class QVBoxLayout;
class QGridLayout;
class QEvent;
class QHideEvent;
class QShowEvent;

#include "bridge.hpp"

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);

    // carrega o estado inicial do disco (modelos, engines, serve, jobs)
    void bootstrap();

    // true depois que o primeiro loadState() terminou — o modo --shot espera
    // por este sinal em vez de confiar num tempo fixo (cache frio do SO pode
    // atrasar a leitura do estado além de qualquer timer).
    bool stateLoaded() const { return state_loaded_; }

public slots:
    void loadState();

protected:
    // janela escondida ou minimizada: para o polling em disco até voltar
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void changeEvent(QEvent* e) override;

private:
    // --- montagem da interface -------------------------------------------------
    void buildSidebar();
    void buildHeader();
    void buildTabs();
    QWidget* buildSettingsView();
    QWidget* buildAddView();
    QWidget* buildServerView();
    QWidget* buildDiagView();
    QWidget* buildAboutView();
    void resumePolling();

    // --- helpers visuais ---------------------------------------------------------
    static QFrame* card(QVBoxLayout* into, const QString& title, const QString& hint = QString(),
                        QLabel** count = nullptr);
    static QLabel* hintLabel(const QString& text);
    static QLabel* tagLabel(const QString& cls, const QString& text);
    static QLabel* infoTip(const QString& tip);
    static QWidget* fieldBox(const QString& name, QWidget* control, const QString& help = QString(),
                             const QString& tip = QString());
    static QPushButton* disclosureBtn(const QString& closed, const QString& open, QWidget* holder,
                                      const QString& tip = QString());
    static QFrame* hairline();
    QPlainTextEdit* logBox(int rows = 8);
    QLineEdit* numberField(const QString& placeholder, bool allow_negative = false);

    // --- estado e listas ------------------------------------------------------------
    void renderList();
    void selectModel(const QString& id);
    sjson::Json current_model_json() const;   // o modelo selecionado como Json de domínio
    QString selected_id() const { return current_id_; }
    sjson::Json model_by_id(const QJsonArray& models, const QString& id) const;

    // --- ajustes -------------------------------------------------------------------
    void fillSettings(const QJsonObject& m);
    void fillExtra(const QJsonObject& extra);
    QJsonObject collectExtra() const;
    QJsonObject collect() const;
    void buildUi();
    void applyLanguage();
    void applyPatch(const QJsonObject& patch);
    void renderCatalog(const QJsonObject& catalog);
    QWidget* buildOptionWidget(const QJsonObject& spec, const QString& cat_id);
    void markDirty();
    void refreshPreview();
    void saveModel();
    void clearFields();

    // --- servir ----------------------------------------------------------------------
    void renderServe(const QJsonObject& serve);
    void refreshServe();
    void loadModel();
    void stopModel();
    void makeProfile();

    // --- perfis ------------------------------------------------------------------------
    void refreshProfiles();
    void saveProfile();
    void loadProfileFromList();
    void deleteProfile();

    // --- manutenção ---------------------------------------------------------------------
    void destructiveRestore();
    void destructiveDeep();
    void openModelDialog(const QJsonObject& m);
    void confirmModelRemove(bool del, const QString& typed);
    void openPurgeDialog(const QJsonObject& m);
    void confirmPurge(const QString& typed);
    void restoreModel(const QString& id);
    void renderRemovedModels(const QJsonArray& rows);
    // --- adicionar ------------------------------------------------------------------------
    void checkPath();
    void installModel();
    void pollJob();
    static QString jobText(const QJsonObject& job);

    // --- global e motores -------------------------------------------------------------------
    void fillGlobal();
    void saveGlobal();
    void renderEngines(const QJsonObject& engines);
    void renderRemovedEngines(const QJsonObject& engines);
    void reloadEngines();
    void engineUpdate();
    void openEngineDialog(const QJsonObject& e);
    void confirmEngineRemove(bool del, const QString& typed);

    // --- diagnóstico --------------------------------------------------------------------------
    void doctor();
    void logs();

    // --- utilidades ----------------------------------------------------------------------------
    void toast(const QString& text, bool err = false);
    void reveal(const QString& path, const QString& label);
    void copyText(const QString& text, const QString& what);
    void openUrl(const QUrl& url);

    // ----------------------------------------------------------------------------------------------
    Bridge* bridge_ = nullptr;

    // estado lido do disco (modelos, engines, serve, jobs)
    QJsonArray models_;
    bool state_loaded_ = false;
    QJsonArray removed_models_;
    QJsonObject global_;
    QJsonObject catalog_;
    QJsonObject engines_;
    QJsonObject serve_;
    QJsonObject job_;
    QString strata_;
    QString current_id_;
    bool job_was_running_ = false;

    QTimer* serve_timer_ = nullptr;
    QTimer* job_timer_ = nullptr;

    // sidebar
    QListWidget* model_list_ = nullptr;
    QLabel* model_count_ = nullptr;
    QLabel* strata_path_label_ = nullptr;
    QPushButton* btn_add_ = nullptr;
    QPushButton* btn_open_installs_ = nullptr;
    QPushButton* btn_open_data_ = nullptr;

    // cabeçalho
    QLabel* model_title_ = nullptr;
    QLabel* model_id_label_ = nullptr;
    QLabel* model_flag_ = nullptr;
    QPushButton* btn_refresh_ = nullptr;

    QTabWidget* tabs_ = nullptr;

    // aba: ajustes
    QWidget* settings_body_ = nullptr;
    QLabel* id_tag_ = nullptr;
    QGridLayout* info_grid_ = nullptr;
    QFrame* info_card_ = nullptr;
    QLabel* serve_state_ = nullptr;
    QPushButton* btn_serve_load_ = nullptr;
    QPushButton* btn_serve_stop_ = nullptr;
    QPushButton* btn_serve_open_ = nullptr;
    QLabel* serve_note_ = nullptr;
    QPlainTextEdit* serve_log_ = nullptr;
    QPushButton* btn_make_profile_ = nullptr;
    QLabel* term_profile_note_ = nullptr;
    QPlainTextEdit* profile_out_ = nullptr;

    QLineEdit* le_context_ = nullptr;
    QLineEdit* le_kv_ = nullptr;
    QLineEdit* le_kv_resident_ = nullptr;
    QWidget* sidebar_ = nullptr;
    QWidget* header_widget_ = nullptr;
    QLineEdit* le_vram_ = nullptr;
    QLineEdit* le_prefill_ = nullptr;
    QComboBox* cb_mtp_ = nullptr;
    QLineEdit* le_mtp_spec_ = nullptr;
    QLineEdit* le_parallel_ = nullptr;
    QLineEdit* le_port_ = nullptr;
    QLineEdit* le_drafting_ = nullptr;
    QLineEdit* le_effort_ = nullptr;
    QLineEdit* le_thinking_ = nullptr;
    QLineEdit* le_spec_ = nullptr;
    QCheckBox* ck_vision_ = nullptr;

    QFrame* groups_card_ = nullptr;
    QVBoxLayout* groups_layout_ = nullptr;
    QHash<QString, QWidget*> opt_widgets_;
    QHash<QString, QString> opt_initial_;

    QPushButton* btn_save_ = nullptr;
    QPushButton* btn_discard_ = nullptr;
    QLabel* save_state_ = nullptr;
    QString fill_id_;                 // id do modelo preenchido no formulário
    bool keep_save_message_ = false;  // preserva "salvo · backup" após o loadState() do save
    QComboBox* lang_combo_ = nullptr;      // seletor de idioma na sidebar
    bool rebuilding_ = false;              // protege applyLanguage na reconstrução da UI
    bool pending_restore_ok_ = false;      // formulário pendente a restaurar após troca de idioma
    QJsonObject pending_restore_;

    QPlainTextEdit* cmd_line_ = nullptr;
    QPlainTextEdit* cmd_args_ = nullptr;
    QPushButton* btn_copy_cmd_ = nullptr;
    QPushButton* btn_copy_args_ = nullptr;
    QPushButton* btn_preview_ = nullptr;
    QPushButton* btn_defaults_ = nullptr;
    QLabel* cmd_note_ = nullptr;

    QComboBox* profile_combo_ = nullptr;
    QPushButton* btn_profile_load_ = nullptr;
    QPushButton* btn_profile_delete_ = nullptr;
    QLineEdit* profile_name_ = nullptr;
    QPushButton* btn_profile_save_ = nullptr;
    QLabel* profile_note_ = nullptr;

    QPushButton* btn_reset_ = nullptr;
    QLabel* reset_note_ = nullptr;
    QPushButton* btn_remove_ = nullptr;
    QLabel* remove_note_ = nullptr;
    QPushButton* btn_deep_ = nullptr;
    QFrame* removed_wrap_ = nullptr;
    QVBoxLayout* removed_layout_ = nullptr;

    // aba: adicionar
    QLineEdit* le_path_ = nullptr;
    QPushButton* btn_check_ = nullptr;
    QPlainTextEdit* check_out_ = nullptr;
    QLineEdit* a_family_ = nullptr;
    QLineEdit* a_model_ = nullptr;
    QLineEdit* a_label_ = nullptr;
    QLineEdit* a_context_ = nullptr;
    QCheckBox* a_vision_ = nullptr;
    QPushButton* btn_install_ = nullptr;
    QLabel* job_state_ = nullptr;
    QPlainTextEdit* job_out_ = nullptr;

    // aba: servidor
    QLineEdit* g_data_dir_ = nullptr;
    QLineEdit* g_api_key_ = nullptr;
    QCheckBox* g_other_devices_ = nullptr;
    QPushButton* btn_save_global_ = nullptr;
    QLabel* global_state_ = nullptr;
    QGridLayout* global_info_grid_ = nullptr;
    QFrame* global_info_card_ = nullptr;
    QLabel* engine_total_ = nullptr;
    QVBoxLayout* engine_list_layout_ = nullptr;
    QFrame* engine_list_card_ = nullptr;
    QLabel* engine_state_ = nullptr;
    QPushButton* btn_engine_update_ = nullptr;
    QPushButton* btn_engine_reload_ = nullptr;
    QFrame* engine_removed_wrap_ = nullptr;
    QVBoxLayout* engine_removed_layout_ = nullptr;
    QPushButton* btn_engine_link_ = nullptr;

    // aba: diagnóstico
    QPushButton* btn_doctor_ = nullptr;
    QPushButton* btn_logs_ = nullptr;
    QPlainTextEdit* diag_out_ = nullptr;

    // diálogos em andamento
    QJsonObject model_pending_;
    QJsonObject purge_pending_;
    QJsonObject engine_pending_;
};