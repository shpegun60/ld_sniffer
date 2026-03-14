#include "mainwindow.h"

#include "ldsnifferconfig.h"
#include "ldsnifferrules.h"
#include "ldsnifferrulesdialog.h"
#include "ui_mainwindow.h"

#include <QAction>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFont>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QMenu>
#include <QMenuBar>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QStyle>
#include <QTabWidget>
#include <QTextCursor>
#include <QTimer>
#include <QVBoxLayout>

namespace
{
QString cleanedPathOrEmpty(const QString &path)
{
    const QString trimmed = path.trimmed();
    return trimmed.isEmpty() ? QString() : QDir::cleanPath(trimmed);
}

QString cleanedDirectoryPathOrEmpty(const QString &path)
{
    const QString cleaned = cleanedPathOrEmpty(path);
    if (cleaned.isEmpty())
        return QString();

    const QFileInfo info(cleaned);
    if (info.exists() && info.isFile())
        return QDir::cleanPath(info.absolutePath());

    return cleaned;
}

bool copyFileOverwrite(const QString &sourcePath, const QString &destinationPath)
{
    if (sourcePath.isEmpty() || destinationPath.isEmpty() || sourcePath == destinationPath)
        return false;
    if (!QFileInfo::exists(sourcePath))
        return false;

    QFile::remove(destinationPath);
    return QFile::copy(sourcePath, destinationPath);
}

LdSnifferConfig normalizedDraftConfig(LdSnifferConfig config)
{
    if (!config.installLdBfdAlias) {
        config.originalLinkers.armNoneEabiLdBfdPath.clear();
        config.originalLinkers.ldBfdPath.clear();
        config.patchedLinkers.armNoneEabiLdBfdPath.clear();
        config.patchedLinkers.ldBfdPath.clear();
    }

    if (LdSnifferConfig::linkerSetIsCompleteAndExisting(config.originalLinkers,
                                                        config.installLdBfdAlias)
        || !config.originalLinkers.armNoneEabiLdPath.trimmed().isEmpty()
        || !config.originalLinkers.ldPath.trimmed().isEmpty()
        || (!config.originalLinkers.armNoneEabiLdBfdPath.trimmed().isEmpty()
            && config.installLdBfdAlias)
        || (!config.originalLinkers.ldBfdPath.trimmed().isEmpty() && config.installLdBfdAlias)) {
        config.originalLinkerSourceState =
            LdSnifferConfig::OriginalLinkerSource::CachedOrExplicitPaths;
    } else {
        config.originalLinkerSourceState = LdSnifferConfig::OriginalLinkerSource::Unresolved;
    }

    config.patchedLinkersAutoDetected = false;
    return config;
}

QString displayPath(const QString &path)
{
    return path.isEmpty() ? QObject::tr("<not set>") : path;
}

QString completenessText(const LdSnifferDetectedLinkers &linkers, bool requireBfd)
{
    return LdSnifferConfig::linkerSetIsCompleteAndExisting(linkers, requireBfd)
        ? QObject::tr("complete")
        : QObject::tr("incomplete");
}

void appendLinkerSetLines(QStringList *lines,
                          const QString &title,
                          const LdSnifferDetectedLinkers &linkers,
                          bool includeBfd)
{
    if (lines == nullptr)
        return;

    lines->append(title);
    lines->append(QObject::tr("  arm-none-eabi-ld.exe: %1").arg(displayPath(linkers.armNoneEabiLdPath)));
    lines->append(QObject::tr("  ld.exe: %1").arg(displayPath(linkers.ldPath)));
    lines->append(QObject::tr("  arm-none-eabi-ld.bfd.exe: %1")
                      .arg(includeBfd ? displayPath(linkers.armNoneEabiLdBfdPath)
                                      : QObject::tr("<ignored>")));
    lines->append(QObject::tr("  ld.bfd.exe: %1")
                      .arg(includeBfd ? displayPath(linkers.ldBfdPath)
                                      : QObject::tr("<ignored>")));
}
} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    ui->setupUi(this);
    buildUi();
    loadSettings();
    refreshLogView();
}

MainWindow::~MainWindow()
{
    delete ui;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (hasUnsavedChanges()) {
        QMessageBox messageBox(this);
        messageBox.setWindowTitle(tr("Unsaved Changes"));
        messageBox.setText(tr("There are unsaved linker path changes."));
        messageBox.setInformativeText(tr("Do you want to save them before closing?"));
        messageBox.setStandardButtons(QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        messageBox.setDefaultButton(QMessageBox::Save);

        const int result = messageBox.exec();
        if (result == QMessageBox::Cancel) {
            event->ignore();
            return;
        }
        if (result == QMessageBox::Save)
            saveSettings(true);
    }

    QMainWindow::closeEvent(event);
}

void MainWindow::buildUi()
{
    setWindowTitle(tr("LD Sniffer"));

    auto *settingsMenu = menuBar()->addMenu(tr("&Settings"));
    auto *rulesAction = settingsMenu->addAction(tr("Interception Rules..."));
    connect(rulesAction, &QAction::triggered, this, &MainWindow::openRulesEditor);

    auto *rootLayout = new QVBoxLayout(ui->centralwidget);

    auto *configGroup = new QGroupBox(tr("Linker Configuration"), ui->centralwidget);
    auto *configLayout = new QVBoxLayout(configGroup);

    auto *generalGroup = new QGroupBox(tr("Auto-detect Roots"), configGroup);
    auto *generalLayout = new QFormLayout(generalGroup);

    auto addPathRow = [&](QFormLayout *layout,
                          const QString &label,
                          QLineEdit *&edit,
                          QPushButton **browseButtonOut,
                          const QString &dialogTitle,
                          bool directoryMode) {
        auto *row = new QWidget(layout->parentWidget());
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);

        edit = new QLineEdit(row);
        auto *browseButton = new QPushButton(tr("Browse..."), row);
        if (browseButtonOut != nullptr)
            *browseButtonOut = browseButton;
        rowLayout->addWidget(edit, 1);
        rowLayout->addWidget(browseButton);
        layout->addRow(label, row);

        connect(browseButton, &QPushButton::clicked, this, [this, edit, dialogTitle, directoryMode]() {
            if (directoryMode)
                browseExistingDirectory(edit, dialogTitle);
            else
                browseExistingFile(edit, dialogTitle);
        });
        connect(edit, &QLineEdit::textChanged, this, [this]() {
            refreshStatus();
            updateDirtyState();
        });
    };

    addPathRow(generalLayout,
               tr("CubeIDE path:"),
               m_cubeIdePathEdit,
               nullptr,
               tr("Select CubeIDE directory"),
               true);
    addPathRow(generalLayout,
               tr("Patched linker directory:"),
               m_patchedSearchPathEdit,
               nullptr,
               tr("Select patched linker directory"),
               true);

    m_modeCombo = new QComboBox(generalGroup);
    m_modeCombo->addItem(LdSnifferConfig::modeDisplayName(LdSnifferConfig::Mode::OriginalOnly),
                         static_cast<int>(LdSnifferConfig::Mode::OriginalOnly));
    m_modeCombo->addItem(
        LdSnifferConfig::modeDisplayName(LdSnifferConfig::Mode::MirrorToPatched),
        static_cast<int>(LdSnifferConfig::Mode::MirrorToPatched));
    m_installLdBfdAliasCheckBox =
        new QCheckBox(tr("Enable ld.bfd support and keep ld.bfd.exe wrapper alias"),
                      generalGroup);
    m_installLdBfdAliasCheckBox->setChecked(true);

    generalLayout->addRow(tr("Mode:"), m_modeCombo);
    generalLayout->addRow(QString(), m_installLdBfdAliasCheckBox);

    auto *originalGroup = new QGroupBox(tr("Original Linker Executable Paths"), configGroup);
    auto *originalLayout = new QFormLayout(originalGroup);
    addPathRow(originalLayout,
               tr("arm-none-eabi-ld.exe:"),
               m_originalArmNoneEabiLdEdit,
               nullptr,
               tr("Select original arm-none-eabi-ld.exe"),
               false);
    addPathRow(originalLayout,
               tr("ld.exe:"),
               m_originalLdEdit,
               nullptr,
               tr("Select original ld.exe"),
               false);
    addPathRow(originalLayout,
               tr("arm-none-eabi-ld.bfd.exe:"),
               m_originalArmNoneEabiLdBfdEdit,
               &m_originalArmNoneEabiLdBfdBrowseButton,
               tr("Select original arm-none-eabi-ld.bfd.exe"),
               false);
    addPathRow(originalLayout,
               tr("ld.bfd.exe:"),
               m_originalLdBfdEdit,
               &m_originalLdBfdBrowseButton,
               tr("Select original ld.bfd.exe"),
               false);

    auto *patchedGroup = new QGroupBox(tr("Patched Linker Executable Paths"), configGroup);
    auto *patchedLayout = new QFormLayout(patchedGroup);
    addPathRow(patchedLayout,
               tr("arm-none-eabi-ld.exe:"),
               m_patchedArmNoneEabiLdEdit,
               nullptr,
               tr("Select patched arm-none-eabi-ld.exe"),
               false);
    addPathRow(patchedLayout,
               tr("ld.exe:"),
               m_patchedLdEdit,
               nullptr,
               tr("Select patched ld.exe"),
               false);
    addPathRow(patchedLayout,
               tr("arm-none-eabi-ld.bfd.exe:"),
               m_patchedArmNoneEabiLdBfdEdit,
               &m_patchedArmNoneEabiLdBfdBrowseButton,
               tr("Select patched arm-none-eabi-ld.bfd.exe"),
               false);
    addPathRow(patchedLayout,
               tr("ld.bfd.exe:"),
               m_patchedLdBfdEdit,
               &m_patchedLdBfdBrowseButton,
               tr("Select patched ld.bfd.exe"),
               false);

    auto *actionsRow = new QWidget(configGroup);
    auto *actionsLayout = new QHBoxLayout(actionsRow);
    actionsLayout->setContentsMargins(0, 0, 0, 0);
    m_updatePathsButton = new QPushButton(tr("Update Paths"), actionsRow);
    m_saveSettingsButton = new QPushButton(tr("Save Settings"), actionsRow);
    m_clearLogButton = new QPushButton(tr("Clear Log"), actionsRow);
    actionsLayout->addWidget(m_updatePathsButton);
    actionsLayout->addWidget(m_saveSettingsButton);
    actionsLayout->addWidget(m_clearLogButton);
    actionsLayout->addStretch();

    configLayout->addWidget(generalGroup);
    configLayout->addWidget(originalGroup);
    configLayout->addWidget(patchedGroup);
    configLayout->addWidget(actionsRow);

    m_outputTabs = new QTabWidget(ui->centralwidget);

    auto *statusTab = new QWidget(m_outputTabs);
    auto *statusLayout = new QVBoxLayout(statusTab);
    m_statusView = new QPlainTextEdit(statusTab);
    m_statusView->setReadOnly(true);
    m_statusView->setLineWrapMode(QPlainTextEdit::NoWrap);
    statusLayout->addWidget(m_statusView);

    auto *logTab = new QWidget(m_outputTabs);
    auto *logLayout = new QVBoxLayout(logTab);
    m_logView = new QPlainTextEdit(logTab);
    m_logView->setReadOnly(true);
    m_logView->setLineWrapMode(QPlainTextEdit::NoWrap);
    logLayout->addWidget(m_logView);

    m_outputTabs->addTab(statusTab, tr("Status"));
    m_outputTabs->addTab(logTab, tr("Log"));

    rootLayout->addWidget(configGroup);
    rootLayout->addWidget(m_outputTabs, 1);

    connect(m_updatePathsButton, &QPushButton::clicked, this, [this]() { updatePathsFromRoots(true); });
    connect(m_saveSettingsButton, &QPushButton::clicked, this, [this]() { saveSettings(true); });
    connect(m_clearLogButton, &QPushButton::clicked, this, &MainWindow::clearLog);
    connect(m_modeCombo,
            qOverload<int>(&QComboBox::currentIndexChanged),
            this,
            [this](int) {
                refreshStatus();
                updateDirtyState();
            });
    connect(m_installLdBfdAliasCheckBox, &QCheckBox::toggled, this, [this](bool) {
        updateBfdUiState();
        refreshStatus();
        updateDirtyState();
    });

    m_logRefreshTimer = new QTimer(this);
    m_logRefreshTimer->setInterval(500);
    connect(m_logRefreshTimer, &QTimer::timeout, this, &MainWindow::refreshLogView);
    m_logRefreshTimer->start();

    m_settingsSaveTimer = nullptr;
    updateDirtyState();
}

void MainWindow::loadSettings()
{
    if (m_settingsSaveTimer != nullptr)
        m_settingsSaveTimer->stop();

    QString rulesWarning;
    bool createdRulesFile = false;
    LdSnifferRules::load(&rulesWarning, &createdRulesFile);

    m_savedConfig = normalizedDraftConfig(LdSnifferConfig::load());
    applyConfigToEditors(m_savedConfig);
    updateBfdUiState();
    syncWrapperAliases();
    refreshStatus();
    updateDirtyState();

    if (!rulesWarning.isEmpty()) {
        statusBar()->showMessage(tr("Rules warning: %1").arg(rulesWarning), 7000);
    } else if (createdRulesFile) {
        statusBar()->showMessage(tr("Rules JSON created with built-in defaults."), 5000);
    }

    if (m_settingsSaveTimer != nullptr)
        m_settingsSaveTimer->stop();
}

void MainWindow::saveSettings(bool userInitiated)
{
    const LdSnifferConfig draftConfig = normalizedDraftConfig(buildDraftConfig());
    draftConfig.save();
    m_savedConfig = draftConfig;
    applyConfigToEditors(m_savedConfig);
    updateBfdUiState();
    syncWrapperAliases();

    if (userInitiated && m_settingsSaveTimer != nullptr)
        m_settingsSaveTimer->stop();

    if (userInitiated)
        statusBar()->showMessage(tr("Settings saved."), 3000);
    refreshStatus();
    updateDirtyState();
}

void MainWindow::scheduleSaveSettings()
{
}

void MainWindow::updatePathsFromRoots(bool userInitiated)
{
    const bool includeBfd = m_installLdBfdAliasCheckBox != nullptr
        && m_installLdBfdAliasCheckBox->isChecked();
    const QString cubeIdePath = cleanedPathOrEmpty(m_cubeIdePathEdit->text());
    const QString patchedSearchPath = cleanedDirectoryPathOrEmpty(m_patchedSearchPathEdit->text());
    bool updatedAnything = false;

    if (!cubeIdePath.isEmpty()) {
        const LdSnifferDetectedLinkers detectedOriginalLinkers =
            LdSnifferConfig::detectCubeIdeLinkers(cubeIdePath, includeBfd);
        m_originalArmNoneEabiLdEdit->setText(detectedOriginalLinkers.armNoneEabiLdPath);
        m_originalLdEdit->setText(detectedOriginalLinkers.ldPath);
        updatedAnything = true;
        if (includeBfd) {
            m_originalArmNoneEabiLdBfdEdit->setText(detectedOriginalLinkers.armNoneEabiLdBfdPath);
            m_originalLdBfdEdit->setText(detectedOriginalLinkers.ldBfdPath);
        }
    }

    if (!patchedSearchPath.isEmpty()) {
        const LdSnifferDetectedLinkers detectedPatchedLinkers =
            LdSnifferConfig::detectSiblingLinkers(patchedSearchPath, includeBfd);
        m_patchedSearchPathEdit->setText(patchedSearchPath);
        m_patchedArmNoneEabiLdEdit->setText(detectedPatchedLinkers.armNoneEabiLdPath);
        m_patchedLdEdit->setText(detectedPatchedLinkers.ldPath);
        updatedAnything = true;
        if (includeBfd) {
            m_patchedArmNoneEabiLdBfdEdit->setText(detectedPatchedLinkers.armNoneEabiLdBfdPath);
            m_patchedLdBfdEdit->setText(detectedPatchedLinkers.ldBfdPath);
        }
    }

    if (userInitiated) {
        statusBar()->showMessage(updatedAnything
                                     ? tr("Paths updated in the UI. Use Save Settings to persist them.")
                                     : tr("Nothing to scan. Set CubeIDE path and/or patched linker directory first."),
                                 4000);
    }

    refreshStatus();
    updateDirtyState();
}

void MainWindow::updateBfdUiState()
{
    const bool enableBfd = m_installLdBfdAliasCheckBox != nullptr
        && m_installLdBfdAliasCheckBox->isChecked();

    if (m_originalArmNoneEabiLdBfdEdit != nullptr)
        m_originalArmNoneEabiLdBfdEdit->setEnabled(enableBfd);
    if (m_originalLdBfdEdit != nullptr)
        m_originalLdBfdEdit->setEnabled(enableBfd);
    if (m_patchedArmNoneEabiLdBfdEdit != nullptr)
        m_patchedArmNoneEabiLdBfdEdit->setEnabled(enableBfd);
    if (m_patchedLdBfdEdit != nullptr)
        m_patchedLdBfdEdit->setEnabled(enableBfd);
    if (m_originalArmNoneEabiLdBfdBrowseButton != nullptr)
        m_originalArmNoneEabiLdBfdBrowseButton->setEnabled(enableBfd);
    if (m_originalLdBfdBrowseButton != nullptr)
        m_originalLdBfdBrowseButton->setEnabled(enableBfd);
    if (m_patchedArmNoneEabiLdBfdBrowseButton != nullptr)
        m_patchedArmNoneEabiLdBfdBrowseButton->setEnabled(enableBfd);
    if (m_patchedLdBfdBrowseButton != nullptr)
        m_patchedLdBfdBrowseButton->setEnabled(enableBfd);
}

bool MainWindow::configsEqual(const LdSnifferConfig &left, const LdSnifferConfig &right) const
{
    return left.cubeIdePath == right.cubeIdePath
        && left.patchedLinkerSearchPath == right.patchedLinkerSearchPath
        && left.originalLinkers.armNoneEabiLdPath == right.originalLinkers.armNoneEabiLdPath
        && left.originalLinkers.ldPath == right.originalLinkers.ldPath
        && left.patchedLinkers.armNoneEabiLdPath == right.patchedLinkers.armNoneEabiLdPath
        && left.patchedLinkers.ldPath == right.patchedLinkers.ldPath
        && left.mode == right.mode
        && left.installLdBfdAlias == right.installLdBfdAlias
        && (!left.installLdBfdAlias
            || (left.originalLinkers.armNoneEabiLdBfdPath
                    == right.originalLinkers.armNoneEabiLdBfdPath
                && left.originalLinkers.ldBfdPath == right.originalLinkers.ldBfdPath
                && left.patchedLinkers.armNoneEabiLdBfdPath
                    == right.patchedLinkers.armNoneEabiLdBfdPath
                && left.patchedLinkers.ldBfdPath == right.patchedLinkers.ldBfdPath));
}

bool MainWindow::hasUnsavedChanges() const
{
    return !configsEqual(normalizedDraftConfig(buildDraftConfig()), m_savedConfig);
}

void MainWindow::applyDirtyStyle(QWidget *widget, bool dirty)
{
    if (widget == nullptr)
        return;

    if (!widget->property("_ldsnifferBasePalette").isValid())
        widget->setProperty("_ldsnifferBasePalette", widget->palette());
    if (!widget->property("_ldsnifferBaseFont").isValid())
        widget->setProperty("_ldsnifferBaseFont", widget->font());

    const QPalette basePalette =
        widget->property("_ldsnifferBasePalette").value<QPalette>();
    const QFont baseFont =
        widget->property("_ldsnifferBaseFont").value<QFont>();

    widget->setProperty("dirtyField", dirty);

    if (dirty) {
        if (qobject_cast<QLineEdit *>(widget) != nullptr) {
            QPalette palette = basePalette;
            palette.setColor(QPalette::Base, QColor(QStringLiteral("#fff8db")));
            palette.setColor(QPalette::Text, QColor(QStringLiteral("#1f2328")));
            widget->setPalette(palette);
            widget->setFont(baseFont);
        } else if (qobject_cast<QCheckBox *>(widget) != nullptr) {
            QPalette palette = basePalette;
            palette.setColor(QPalette::WindowText, QColor(QStringLiteral("#8a4b00")));
            QFont font = baseFont;
            font.setBold(true);
            widget->setPalette(palette);
            widget->setFont(font);
        } else if (qobject_cast<QComboBox *>(widget) != nullptr) {
            QPalette palette = basePalette;
            palette.setColor(QPalette::Button, QColor(QStringLiteral("#fff8db")));
            palette.setColor(QPalette::Base, QColor(QStringLiteral("#fff8db")));
            palette.setColor(QPalette::Text, QColor(QStringLiteral("#1f2328")));
            palette.setColor(QPalette::ButtonText, QColor(QStringLiteral("#1f2328")));
            widget->setPalette(palette);
            widget->setFont(baseFont);
        }
    } else {
        widget->setPalette(basePalette);
        widget->setFont(baseFont);
    }
}

void MainWindow::updateDirtyState()
{
    const LdSnifferConfig currentConfig = normalizedDraftConfig(buildDraftConfig());
    const bool compareBfd = currentConfig.installLdBfdAlias;

    applyDirtyStyle(m_cubeIdePathEdit, currentConfig.cubeIdePath != m_savedConfig.cubeIdePath);
    applyDirtyStyle(m_patchedSearchPathEdit,
                    currentConfig.patchedLinkerSearchPath != m_savedConfig.patchedLinkerSearchPath);
    applyDirtyStyle(m_originalArmNoneEabiLdEdit,
                    currentConfig.originalLinkers.armNoneEabiLdPath
                        != m_savedConfig.originalLinkers.armNoneEabiLdPath);
    applyDirtyStyle(m_originalLdEdit,
                    currentConfig.originalLinkers.ldPath != m_savedConfig.originalLinkers.ldPath);
    applyDirtyStyle(m_originalArmNoneEabiLdBfdEdit,
                    compareBfd
                        && currentConfig.originalLinkers.armNoneEabiLdBfdPath
                        != m_savedConfig.originalLinkers.armNoneEabiLdBfdPath);
    applyDirtyStyle(m_originalLdBfdEdit,
                    compareBfd
                        && currentConfig.originalLinkers.ldBfdPath
                        != m_savedConfig.originalLinkers.ldBfdPath);
    applyDirtyStyle(m_patchedArmNoneEabiLdEdit,
                    currentConfig.patchedLinkers.armNoneEabiLdPath
                        != m_savedConfig.patchedLinkers.armNoneEabiLdPath);
    applyDirtyStyle(m_patchedLdEdit,
                    currentConfig.patchedLinkers.ldPath != m_savedConfig.patchedLinkers.ldPath);
    applyDirtyStyle(m_patchedArmNoneEabiLdBfdEdit,
                    compareBfd
                        && currentConfig.patchedLinkers.armNoneEabiLdBfdPath
                        != m_savedConfig.patchedLinkers.armNoneEabiLdBfdPath);
    applyDirtyStyle(m_patchedLdBfdEdit,
                    compareBfd
                        && currentConfig.patchedLinkers.ldBfdPath
                        != m_savedConfig.patchedLinkers.ldBfdPath);
    applyDirtyStyle(m_modeCombo, currentConfig.mode != m_savedConfig.mode);
    applyDirtyStyle(m_installLdBfdAliasCheckBox,
                    currentConfig.installLdBfdAlias != m_savedConfig.installLdBfdAlias);

    const bool dirty = !configsEqual(currentConfig, m_savedConfig);
    m_saveSettingsButton->setEnabled(dirty);
    setWindowTitle(dirty ? tr("LD Sniffer *") : tr("LD Sniffer"));
}

void MainWindow::refreshStatus()
{
    const LdSnifferConfig draftConfig = normalizedDraftConfig(buildDraftConfig());
    const bool includeBfd = draftConfig.installLdBfdAlias;
    const QString requestedToolName =
        QFileInfo(QCoreApplication::applicationFilePath()).fileName();
    const QString resolvedOriginalPath =
        draftConfig.resolvedOriginalLinkerPath(requestedToolName);
    const QString resolvedPatchedPath =
        draftConfig.resolvedPatchedLinkerPath(requestedToolName);
    const QString applicationDirectory = QCoreApplication::applicationDirPath();
    const QString armLdAliasPath =
        QDir(applicationDirectory).filePath(QStringLiteral("arm-none-eabi-ld.exe"));
    const QString armLdBfdAliasPath =
        QDir(applicationDirectory).filePath(QStringLiteral("arm-none-eabi-ld.bfd.exe"));
    const QString ldAliasPath = QDir(applicationDirectory).filePath(QStringLiteral("ld.exe"));
    const QString ldBfdAliasPath =
        QDir(applicationDirectory).filePath(QStringLiteral("ld.bfd.exe"));

    QString patchedSourceText;
    if (LdSnifferConfig::linkerSetIsCompleteAndExisting(draftConfig.patchedLinkers, includeBfd)) {
        patchedSourceText = tr("Cached or explicit paths");
    } else if (!draftConfig.patchedLinkerSearchPath.trimmed().isEmpty()
               || !draftConfig.cubeIdePath.trimmed().isEmpty()) {
        patchedSourceText = tr("Stored paths only. Use Update Paths for re-scan.");
    } else {
        patchedSourceText = tr("Not resolved");
    }

    QStringList statusLines;
    statusLines
        << tr("Mode: %1").arg(LdSnifferConfig::modeDisplayName(draftConfig.mode))
        << tr("Requested wrapper name: %1").arg(requestedToolName.isEmpty() ? tr("<unknown>")
                                                                            : requestedToolName)
        << tr("CubeIDE path: %1").arg(displayPath(draftConfig.cubeIdePath))
        << tr("Patched linker directory: %1")
               .arg(displayPath(draftConfig.patchedLinkerSearchPath))
        << tr("Original linker source: %1")
               .arg(LdSnifferConfig::originalLinkerSourceDisplayName(
                   draftConfig.originalLinkerSource()))
        << tr("Original linker set completeness: %1")
               .arg(completenessText(draftConfig.originalLinkers, includeBfd))
        << tr("Patched linker source: %1").arg(patchedSourceText)
        << tr("Patched linker set completeness: %1")
               .arg(completenessText(draftConfig.patchedLinkers, includeBfd))
        << tr("Resolved original linker for current wrapper name: %1")
               .arg(displayPath(resolvedOriginalPath))
        << tr("Resolved patched linker for current wrapper name: %1")
               .arg(displayPath(resolvedPatchedPath))
        << tr("Wrapper aliases:")
        << tr("  arm-none-eabi-ld.exe = %1")
               .arg(QFileInfo::exists(armLdAliasPath) ? tr("present") : tr("missing"))
        << tr("  ld.exe = %1").arg(QFileInfo::exists(ldAliasPath) ? tr("present") : tr("missing"))
        << tr("  arm-none-eabi-ld.bfd.exe = %1")
               .arg(draftConfig.installLdBfdAlias
                        ? (QFileInfo::exists(armLdBfdAliasPath) ? tr("present") : tr("missing"))
                        : tr("disabled"))
        << tr("  ld.bfd.exe = %1")
               .arg(draftConfig.installLdBfdAlias
                        ? (QFileInfo::exists(ldBfdAliasPath) ? tr("present") : tr("missing"))
                        : tr("disabled"))
        << tr("Interception rules file: %1").arg(LdSnifferRules::rulesFilePath())
        << tr("Log file: %1").arg(LdSnifferConfig::logFilePath())
        << QString()
        << tr("Search behavior:")
        << tr("  Startup: no automatic scanning is performed.")
        << tr("  Save Settings: stores the current field values only.")
        << tr("  Update Paths: forces re-scan from the configured root paths and fills the fields.")
        << tr("  ld.bfd support: if disabled, ld.bfd paths are ignored, not searched, and not required.")
        << tr("  If CubeIDE path or patched root path is empty, Update Paths skips that side.")
        << QString();

    appendLinkerSetLines(&statusLines,
                         tr("Manual original linker paths:"),
                         draftConfig.originalLinkers,
                         includeBfd);
    statusLines << QString();
    appendLinkerSetLines(&statusLines,
                         tr("Manual patched linker paths:"),
                         draftConfig.patchedLinkers,
                         includeBfd);

    if (m_statusView != nullptr)
        m_statusView->setPlainText(statusLines.join(QLatin1Char('\n')));
}

void MainWindow::syncWrapperAliases()
{
    const QString applicationDirectory = QCoreApplication::applicationDirPath();
    const QString preferredSourcePath =
        QDir(applicationDirectory).filePath(QStringLiteral("ld_sniffer.exe"));
    const QString sourcePath =
        QFileInfo::exists(preferredSourcePath) ? preferredSourcePath
                                               : QCoreApplication::applicationFilePath();
    const QString armLdAliasPath =
        QDir(applicationDirectory).filePath(QStringLiteral("arm-none-eabi-ld.exe"));
    const QString armLdBfdAliasPath =
        QDir(applicationDirectory).filePath(QStringLiteral("arm-none-eabi-ld.bfd.exe"));
    const QString ldAliasPath = QDir(applicationDirectory).filePath(QStringLiteral("ld.exe"));
    const QString ldBfdAliasPath =
        QDir(applicationDirectory).filePath(QStringLiteral("ld.bfd.exe"));

    if (sourcePath != armLdAliasPath)
        copyFileOverwrite(sourcePath, armLdAliasPath);
    if (sourcePath != ldAliasPath)
        copyFileOverwrite(sourcePath, ldAliasPath);

    if (m_installLdBfdAliasCheckBox != nullptr && m_installLdBfdAliasCheckBox->isChecked()) {
        if (sourcePath != armLdBfdAliasPath)
            copyFileOverwrite(sourcePath, armLdBfdAliasPath);
        if (sourcePath != ldBfdAliasPath)
            copyFileOverwrite(sourcePath, ldBfdAliasPath);
    } else {
        QFile::remove(armLdBfdAliasPath);
        QFile::remove(ldBfdAliasPath);
    }
}

void MainWindow::browseExistingDirectory(QLineEdit *edit, const QString &title)
{
    if (edit == nullptr)
        return;

    const QString initialPath =
        edit->text().trimmed().isEmpty() ? QDir::currentPath() : edit->text().trimmed();
    const QString directoryPath = QFileDialog::getExistingDirectory(this, title, initialPath);
    if (directoryPath.isEmpty())
        return;

    edit->setText(QDir::cleanPath(directoryPath));
}

void MainWindow::browseExistingFile(QLineEdit *edit, const QString &title)
{
    if (edit == nullptr)
        return;

    const QString initialPath =
        edit->text().trimmed().isEmpty() ? QDir::currentPath() : edit->text().trimmed();
    const QString filePath = QFileDialog::getOpenFileName(
        this,
        title,
        initialPath,
        tr("Executable files (*.exe);;All files (*.*)"));
    if (filePath.isEmpty())
        return;

    edit->setText(QDir::cleanPath(filePath));
}

LdSnifferConfig MainWindow::buildDraftConfig() const
{
    LdSnifferConfig config;
    config.cubeIdePath = cleanedPathOrEmpty(m_cubeIdePathEdit->text());
    config.patchedLinkerSearchPath = cleanedDirectoryPathOrEmpty(m_patchedSearchPathEdit->text());
    config.originalLinkers.armNoneEabiLdPath =
        cleanedPathOrEmpty(m_originalArmNoneEabiLdEdit->text());
    config.originalLinkers.armNoneEabiLdBfdPath =
        cleanedPathOrEmpty(m_originalArmNoneEabiLdBfdEdit->text());
    config.originalLinkers.ldPath = cleanedPathOrEmpty(m_originalLdEdit->text());
    config.originalLinkers.ldBfdPath = cleanedPathOrEmpty(m_originalLdBfdEdit->text());
    config.patchedLinkers.armNoneEabiLdPath =
        cleanedPathOrEmpty(m_patchedArmNoneEabiLdEdit->text());
    config.patchedLinkers.armNoneEabiLdBfdPath =
        cleanedPathOrEmpty(m_patchedArmNoneEabiLdBfdEdit->text());
    config.patchedLinkers.ldPath = cleanedPathOrEmpty(m_patchedLdEdit->text());
    config.patchedLinkers.ldBfdPath = cleanedPathOrEmpty(m_patchedLdBfdEdit->text());
    config.mode = static_cast<LdSnifferConfig::Mode>(m_modeCombo->currentData().toInt());
    config.installLdBfdAlias = m_installLdBfdAliasCheckBox->isChecked();
    return config;
}

void MainWindow::applyConfigToEditors(const LdSnifferConfig &config)
{
    const QSignalBlocker blockCubeIde(*m_cubeIdePathEdit);
    const QSignalBlocker blockPatchedSearch(*m_patchedSearchPathEdit);
    const QSignalBlocker blockOriginalArm(*m_originalArmNoneEabiLdEdit);
    const QSignalBlocker blockOriginalLd(*m_originalLdEdit);
    const QSignalBlocker blockOriginalArmBfd(*m_originalArmNoneEabiLdBfdEdit);
    const QSignalBlocker blockOriginalLdBfd(*m_originalLdBfdEdit);
    const QSignalBlocker blockPatchedArm(*m_patchedArmNoneEabiLdEdit);
    const QSignalBlocker blockPatchedLd(*m_patchedLdEdit);
    const QSignalBlocker blockPatchedArmBfd(*m_patchedArmNoneEabiLdBfdEdit);
    const QSignalBlocker blockPatchedLdBfd(*m_patchedLdBfdEdit);
    const QSignalBlocker blockMode(*m_modeCombo);
    const QSignalBlocker blockInstallLdBfd(*m_installLdBfdAliasCheckBox);

    m_cubeIdePathEdit->setText(config.cubeIdePath);
    m_patchedSearchPathEdit->setText(cleanedDirectoryPathOrEmpty(config.patchedLinkerSearchPath));
    m_originalArmNoneEabiLdEdit->setText(config.originalLinkers.armNoneEabiLdPath);
    m_originalArmNoneEabiLdBfdEdit->setText(config.originalLinkers.armNoneEabiLdBfdPath);
    m_originalLdEdit->setText(config.originalLinkers.ldPath);
    m_originalLdBfdEdit->setText(config.originalLinkers.ldBfdPath);
    m_patchedArmNoneEabiLdEdit->setText(config.patchedLinkers.armNoneEabiLdPath);
    m_patchedArmNoneEabiLdBfdEdit->setText(config.patchedLinkers.armNoneEabiLdBfdPath);
    m_patchedLdEdit->setText(config.patchedLinkers.ldPath);
    m_patchedLdBfdEdit->setText(config.patchedLinkers.ldBfdPath);
    m_installLdBfdAliasCheckBox->setChecked(config.installLdBfdAlias);
    const int modeIndex = m_modeCombo->findData(static_cast<int>(config.mode));
    m_modeCombo->setCurrentIndex(modeIndex >= 0 ? modeIndex : 0);
}

void MainWindow::clearLog()
{
    QFile file(LdSnifferConfig::logFilePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        QMessageBox::critical(this,
                              tr("Clear Log Error"),
                              tr("Cannot clear '%1'.").arg(LdSnifferConfig::logFilePath()));
        return;
    }
    file.close();
    m_lastLogText.clear();
    m_logView->clear();
    statusBar()->showMessage(tr("Log cleared."), 3000);
}

void MainWindow::refreshLogView()
{
    QFile file(LdSnifferConfig::logFilePath());
    if (!file.exists()) {
        if (!m_lastLogText.isEmpty()) {
            m_lastLogText.clear();
            m_logView->clear();
        }
        return;
    }

    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return;

    const QString logText = QString::fromUtf8(file.readAll());
    file.close();
    if (logText == m_lastLogText)
        return;

    const bool atBottom = m_logView->verticalScrollBar() == nullptr
        || m_logView->verticalScrollBar()->value() >= m_logView->verticalScrollBar()->maximum() - 2;

    m_lastLogText = logText;
    m_logView->setPlainText(logText);
    if (atBottom)
        m_logView->moveCursor(QTextCursor::End);
}

void MainWindow::openRulesEditor()
{
    QString warning;
    bool createdRulesFile = false;
    const LdSnifferRules rules = LdSnifferRules::load(&warning, &createdRulesFile);

    if (!warning.isEmpty()) {
        QMessageBox::warning(this,
                             tr("Rules Warning"),
                             warning);
    } else if (createdRulesFile) {
        statusBar()->showMessage(tr("Rules JSON created with built-in defaults."), 5000);
    }

    LdSnifferRulesDialog dialog(rules, this);
    if (dialog.exec() != QDialog::Accepted)
        return;

    statusBar()->showMessage(tr("Interception rules saved."), 4000);
    refreshStatus();
}
