#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "ldsnifferconfig.h"

#include <QMainWindow>

class QComboBox;
class QCheckBox;
class QCloseEvent;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTimer;
class QWidget;

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private:
    void closeEvent(QCloseEvent *event) override;
    void buildUi();
    void loadSettings();
    void saveSettings(bool userInitiated = true);
    void scheduleSaveSettings();
    void refreshStatus();
    void syncWrapperAliases();
    void browseExistingDirectory(QLineEdit *edit, const QString &title);
    void browseExistingFile(QLineEdit *edit, const QString &title);
    void updatePathsFromRoots(bool userInitiated = true);
    void updateBfdUiState();
    bool configsEqual(const LdSnifferConfig &left, const LdSnifferConfig &right) const;
    bool hasUnsavedChanges() const;
    void applyDirtyStyle(QWidget *widget, bool dirty);
    void updateDirtyState();
    LdSnifferConfig buildDraftConfig() const;
    void applyConfigToEditors(const LdSnifferConfig &config);
    void clearLog();
    void refreshLogView();
    void openRulesEditor();

    Ui::MainWindow *ui;
    QLineEdit *m_cubeIdePathEdit = nullptr;
    QLineEdit *m_patchedSearchPathEdit = nullptr;
    QLineEdit *m_originalArmNoneEabiLdEdit = nullptr;
    QLineEdit *m_originalArmNoneEabiLdBfdEdit = nullptr;
    QLineEdit *m_originalLdEdit = nullptr;
    QLineEdit *m_originalLdBfdEdit = nullptr;
    QLineEdit *m_patchedArmNoneEabiLdEdit = nullptr;
    QLineEdit *m_patchedArmNoneEabiLdBfdEdit = nullptr;
    QLineEdit *m_patchedLdEdit = nullptr;
    QLineEdit *m_patchedLdBfdEdit = nullptr;
    QComboBox *m_modeCombo = nullptr;
    QCheckBox *m_installLdBfdAliasCheckBox = nullptr;
    QPushButton *m_originalArmNoneEabiLdBfdBrowseButton = nullptr;
    QPushButton *m_originalLdBfdBrowseButton = nullptr;
    QPushButton *m_patchedArmNoneEabiLdBfdBrowseButton = nullptr;
    QPushButton *m_patchedLdBfdBrowseButton = nullptr;
    QTabWidget *m_outputTabs = nullptr;
    QPlainTextEdit *m_statusView = nullptr;
    QPlainTextEdit *m_logView = nullptr;
    QPushButton *m_updatePathsButton = nullptr;
    QPushButton *m_saveSettingsButton = nullptr;
    QPushButton *m_clearLogButton = nullptr;
    QTimer *m_logRefreshTimer = nullptr;
    QTimer *m_settingsSaveTimer = nullptr;
    QString m_lastLogText;
    LdSnifferConfig m_savedConfig;
};
#endif // MAINWINDOW_H
