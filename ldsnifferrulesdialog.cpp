#include "ldsnifferrulesdialog.h"

#include <QAbstractItemView>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTabWidget>
#include <QVBoxLayout>

namespace
{
QTableWidget *createSingleColumnTable(QWidget *parent)
{
    auto *table = new QTableWidget(parent);
    table->setColumnCount(1);
    table->setHorizontalHeaderLabels({QObject::tr("Value")});
    table->horizontalHeader()->setStretchLastSection(true);
    table->verticalHeader()->setVisible(false);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setAlternatingRowColors(true);
    return table;
}

bool containsValue(const QStringList &values, const QString &candidate, Qt::CaseSensitivity cs)
{
    for (const QString &value : values) {
        if (QString::compare(value, candidate, cs) == 0)
            return true;
    }

    return false;
}

int indexOfValue(const QStringList &values, const QString &candidate, Qt::CaseSensitivity cs)
{
    for (int index = 0; index < values.size(); ++index) {
        if (QString::compare(values.at(index), candidate, cs) == 0)
            return index;
    }

    return -1;
}
} // namespace

LdSnifferRulesDialog::LdSnifferRulesDialog(const LdSnifferRules &rules, QWidget *parent)
    : QDialog(parent)
    , m_rules(rules)
{
    m_rules.normalize();
    buildUi();
    populateTables();
    updateButtons();
}

LdSnifferRules LdSnifferRulesDialog::rules() const
{
    LdSnifferRules normalized = m_rules;
    normalized.normalize();
    return normalized;
}

void LdSnifferRulesDialog::buildUi()
{
    setWindowTitle(tr("Interception Rules"));
    resize(980, 720);

    auto *rootLayout = new QVBoxLayout(this);

    auto *introLabel = new QLabel(
        tr("Built-in defaults are always active and cannot be removed. "
           "This editor only adds custom rules on top of them and saves those additions into JSON."),
        this);
    introLabel->setWordWrap(true);
    rootLayout->addWidget(introLabel);

    m_rulesPathLabel = new QLabel(tr("Rules file: %1").arg(LdSnifferRules::rulesFilePath()), this);
    m_rulesPathLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    rootLayout->addWidget(m_rulesPathLabel);

    m_tabWidget = new QTabWidget(this);
    m_tabs.append(createTab(Category::FileSuffixes,
                            tr("File Suffixes"),
                            tr("Used to detect suspicious file-like values in unknown options. "
                               "Examples: elf, map, rsp, json.")));
    m_tabs.append(createTab(Category::HandledOutputOptions,
                            tr("Handled Output Options"),
                            tr("Long options that produce output files and must be rewritten to temporary paths "
                               "for the patched linker run. Built-in examples: --dependency-file, --out-implib.")));
    m_tabs.append(createTab(Category::KnownInputOrSearchOptions,
                            tr("Known Input/Search Options"),
                            tr("Long options that accept file-like paths but are treated as inputs or search paths. "
                               "They are excluded from suspicious-output warnings.")));
    m_tabs.append(createTab(Category::HandledOutputPrefixes,
                            tr("Handled Output Prefixes"),
                            tr("Argument prefixes whose path part should be rewritten for the patched linker run. "
                               "Built-in example: -plugin-opt=-fresolution=")));
    rootLayout->addWidget(m_tabWidget, 1);

    auto *buttonRow = new QHBoxLayout();
    auto *reloadButton = new QPushButton(tr("Reload From JSON"), this);
    auto *resetButton = new QPushButton(tr("Reset Custom Additions"), this);
    auto *buttonBox = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel,
                                           Qt::Horizontal,
                                           this);
    buttonBox->button(QDialogButtonBox::Save)->setText(tr("Save"));
    buttonRow->addWidget(reloadButton);
    buttonRow->addWidget(resetButton);
    buttonRow->addStretch();
    buttonRow->addWidget(buttonBox);
    rootLayout->addLayout(buttonRow);

    connect(reloadButton, &QPushButton::clicked, this, &LdSnifferRulesDialog::reloadFromDisk);
    connect(resetButton, &QPushButton::clicked, this, &LdSnifferRulesDialog::resetCustomAdditions);
    connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttonBox, &QDialogButtonBox::accepted, this, &LdSnifferRulesDialog::saveAndAccept);
}

LdSnifferRulesDialog::TabWidgets LdSnifferRulesDialog::createTab(Category category,
                                                                 const QString &title,
                                                                 const QString &description)
{
    TabWidgets tab;
    tab.category = category;

    auto *page = new QWidget(m_tabWidget);
    auto *pageLayout = new QVBoxLayout(page);

    tab.descriptionLabel = new QLabel(description, page);
    tab.descriptionLabel->setWordWrap(true);
    pageLayout->addWidget(tab.descriptionLabel);

    auto *defaultsGroup = new QGroupBox(tr("Built-in Defaults (always active)"), page);
    auto *defaultsLayout = new QVBoxLayout(defaultsGroup);
    tab.defaultsTable = createSingleColumnTable(defaultsGroup);
    defaultsLayout->addWidget(tab.defaultsTable);
    pageLayout->addWidget(defaultsGroup, 1);

    auto *customGroup = new QGroupBox(tr("Custom Additions (saved to JSON)"), page);
    auto *customLayout = new QVBoxLayout(customGroup);
    tab.customTable = createSingleColumnTable(customGroup);
    customLayout->addWidget(tab.customTable, 1);

    auto *customButtonsLayout = new QHBoxLayout();
    tab.addButton = new QPushButton(tr("Add"), customGroup);
    tab.editButton = new QPushButton(tr("Edit"), customGroup);
    tab.removeButton = new QPushButton(tr("Remove"), customGroup);
    customButtonsLayout->addWidget(tab.addButton);
    customButtonsLayout->addWidget(tab.editButton);
    customButtonsLayout->addWidget(tab.removeButton);
    customButtonsLayout->addStretch();
    customLayout->addLayout(customButtonsLayout);
    pageLayout->addWidget(customGroup, 1);

    connect(tab.addButton, &QPushButton::clicked, this, [this, category]() { addCustomEntry(category); });
    connect(tab.editButton, &QPushButton::clicked, this, [this, category]() { editCustomEntry(category); });
    connect(tab.removeButton, &QPushButton::clicked, this, [this, category]() { removeCustomEntry(category); });
    connect(tab.customTable, &QTableWidget::itemSelectionChanged, this, &LdSnifferRulesDialog::updateButtons);
    connect(tab.customTable, &QTableWidget::itemDoubleClicked, this, [this, category]() {
        editCustomEntry(category);
    });

    m_tabWidget->addTab(page, title);
    return tab;
}

QStringList LdSnifferRulesDialog::builtInValues(Category category) const
{
    switch (category) {
    case Category::FileSuffixes:
        return LdSnifferRules::builtInFileSuffixes();
    case Category::HandledOutputOptions:
        return LdSnifferRules::builtInHandledOutputOptions();
    case Category::KnownInputOrSearchOptions:
        return LdSnifferRules::builtInKnownInputOrSearchOptions();
    case Category::HandledOutputPrefixes:
        return LdSnifferRules::builtInHandledOutputPrefixes();
    }

    return {};
}

QStringList LdSnifferRulesDialog::customValues(Category category) const
{
    switch (category) {
    case Category::FileSuffixes:
        return m_rules.customFileSuffixes;
    case Category::HandledOutputOptions:
        return m_rules.customHandledOutputOptions;
    case Category::KnownInputOrSearchOptions:
        return m_rules.customKnownInputOrSearchOptions;
    case Category::HandledOutputPrefixes:
        return m_rules.customHandledOutputPrefixes;
    }

    return {};
}

void LdSnifferRulesDialog::setCustomValues(Category category, const QStringList &values)
{
    switch (category) {
    case Category::FileSuffixes:
        m_rules.customFileSuffixes = values;
        break;
    case Category::HandledOutputOptions:
        m_rules.customHandledOutputOptions = values;
        break;
    case Category::KnownInputOrSearchOptions:
        m_rules.customKnownInputOrSearchOptions = values;
        break;
    case Category::HandledOutputPrefixes:
        m_rules.customHandledOutputPrefixes = values;
        break;
    }

    m_rules.normalize();
    populateTables();
    updateButtons();
}

QString LdSnifferRulesDialog::normalizeEntry(Category category, const QString &value) const
{
    QString normalized = value.trimmed();
    if (category == Category::FileSuffixes) {
        while (normalized.startsWith(QLatin1Char('.')))
            normalized.remove(0, 1);
        normalized = normalized.toLower();
    }

    return normalized;
}

QString LdSnifferRulesDialog::categoryTitle(Category category) const
{
    switch (category) {
    case Category::FileSuffixes:
        return tr("file suffix");
    case Category::HandledOutputOptions:
        return tr("handled output option");
    case Category::KnownInputOrSearchOptions:
        return tr("known input/search option");
    case Category::HandledOutputPrefixes:
        return tr("handled output prefix");
    }

    return tr("value");
}

void LdSnifferRulesDialog::populateTables()
{
    for (const TabWidgets &tab : m_tabs) {
        populateTable(tab.defaultsTable, builtInValues(tab.category));
        populateTable(tab.customTable, customValues(tab.category));
    }
}

void LdSnifferRulesDialog::populateTable(QTableWidget *table, const QStringList &values)
{
    if (table == nullptr)
        return;

    table->setRowCount(values.size());
    for (int row = 0; row < values.size(); ++row) {
        auto *item = new QTableWidgetItem(values.at(row));
        item->setFlags(item->flags() & ~Qt::ItemIsEditable);
        table->setItem(row, 0, item);
    }

    table->resizeColumnsToContents();
    table->resizeRowsToContents();
}

void LdSnifferRulesDialog::updateButtons()
{
    for (const TabWidgets &tab : m_tabs) {
        const bool hasSelection = tab.customTable != nullptr
            && tab.customTable->currentRow() >= 0;
        if (tab.editButton != nullptr)
            tab.editButton->setEnabled(hasSelection);
        if (tab.removeButton != nullptr)
            tab.removeButton->setEnabled(hasSelection);
    }
}

void LdSnifferRulesDialog::addCustomEntry(Category category)
{
    bool ok = false;
    const QString enteredValue = QInputDialog::getText(this,
                                                       tr("Add Custom Rule"),
                                                       tr("Enter new %1:").arg(categoryTitle(category)),
                                                       QLineEdit::Normal,
                                                       QString(),
                                                       &ok);
    if (!ok)
        return;

    const QString normalized = normalizeEntry(category, enteredValue);
    if (normalized.isEmpty()) {
        QMessageBox::warning(this,
                             tr("Invalid Value"),
                             tr("The entered value is empty after normalization."));
        return;
    }

    const QStringList defaults = builtInValues(category);
    const Qt::CaseSensitivity caseSensitivity =
        category == Category::FileSuffixes ? Qt::CaseInsensitive : Qt::CaseSensitive;

    if (containsValue(defaults, normalized, caseSensitivity)) {
        QMessageBox::information(this,
                                 tr("Already Covered"),
                                 tr("This value already exists in the built-in defaults and does not need a custom entry."));
        return;
    }

    QStringList values = customValues(category);
    if (containsValue(values, normalized, caseSensitivity)) {
        QMessageBox::information(this,
                                 tr("Already Present"),
                                 tr("This custom value is already present."));
        return;
    }

    values.append(normalized);
    setCustomValues(category, values);
}

void LdSnifferRulesDialog::editCustomEntry(Category category)
{
    const QString currentValue = customSelectionValue(category);
    if (currentValue.isEmpty())
        return;

    bool ok = false;
    const QString enteredValue = QInputDialog::getText(this,
                                                       tr("Edit Custom Rule"),
                                                       tr("Edit %1:").arg(categoryTitle(category)),
                                                       QLineEdit::Normal,
                                                       currentValue,
                                                       &ok);
    if (!ok)
        return;

    const QString normalized = normalizeEntry(category, enteredValue);
    if (normalized.isEmpty()) {
        QMessageBox::warning(this,
                             tr("Invalid Value"),
                             tr("The entered value is empty after normalization."));
        return;
    }

    const QStringList defaults = builtInValues(category);
    const Qt::CaseSensitivity caseSensitivity =
        category == Category::FileSuffixes ? Qt::CaseInsensitive : Qt::CaseSensitive;

    if (containsValue(defaults, normalized, caseSensitivity)) {
        QMessageBox::information(this,
                                 tr("Already Covered"),
                                 tr("This value already exists in the built-in defaults and does not need a custom entry."));
        return;
    }

    QStringList values = customValues(category);
    const int currentIndex = indexOfValue(values, currentValue, caseSensitivity);
    if (currentIndex < 0)
        return;

    const int duplicateIndex = indexOfValue(values, normalized, caseSensitivity);
    if (duplicateIndex >= 0 && duplicateIndex != currentIndex) {
        QMessageBox::information(this,
                                 tr("Already Present"),
                                 tr("This custom value is already present."));
        return;
    }

    values[currentIndex] = normalized;
    setCustomValues(category, values);
}

void LdSnifferRulesDialog::removeCustomEntry(Category category)
{
    const QString currentValue = customSelectionValue(category);
    if (currentValue.isEmpty())
        return;

    QStringList values = customValues(category);
    values.removeAll(currentValue);
    setCustomValues(category, values);
}

QString LdSnifferRulesDialog::customSelectionValue(Category category) const
{
    const TabWidgets *tab = tabForCategory(category);
    if (tab == nullptr || tab->customTable == nullptr || tab->customTable->currentRow() < 0)
        return QString();

    const QTableWidgetItem *item = tab->customTable->item(tab->customTable->currentRow(), 0);
    return item == nullptr ? QString() : item->text();
}

void LdSnifferRulesDialog::saveAndAccept()
{
    QString error;
    if (!rules().save(&error)) {
        QMessageBox::critical(this, tr("Save Error"), error);
        return;
    }

    accept();
}

void LdSnifferRulesDialog::reloadFromDisk()
{
    const QMessageBox::StandardButton button = QMessageBox::question(
        this,
        tr("Reload Rules"),
        tr("Discard unsaved rule edits and reload from JSON?"));
    if (button != QMessageBox::Yes)
        return;

    QString warning;
    bool createdFile = false;
    m_rules = LdSnifferRules::load(&warning, &createdFile);
    m_rules.normalize();
    populateTables();
    updateButtons();

    if (!warning.isEmpty()) {
        QMessageBox::warning(this, tr("Rules Warning"), warning);
        return;
    }

    if (createdFile) {
        QMessageBox::information(this,
                                 tr("Rules Created"),
                                 tr("Rules JSON was missing and has been created with built-in defaults."));
    }
}

void LdSnifferRulesDialog::resetCustomAdditions()
{
    const QMessageBox::StandardButton button = QMessageBox::question(
        this,
        tr("Reset Custom Additions"),
        tr("Remove all custom additions from every category? Built-in defaults will remain active."));
    if (button != QMessageBox::Yes)
        return;

    m_rules.customFileSuffixes.clear();
    m_rules.customHandledOutputOptions.clear();
    m_rules.customKnownInputOrSearchOptions.clear();
    m_rules.customHandledOutputPrefixes.clear();
    populateTables();
    updateButtons();
}

LdSnifferRulesDialog::TabWidgets *LdSnifferRulesDialog::tabForCategory(Category category)
{
    for (TabWidgets &tab : m_tabs) {
        if (tab.category == category)
            return &tab;
    }

    return nullptr;
}

const LdSnifferRulesDialog::TabWidgets *LdSnifferRulesDialog::tabForCategory(Category category) const
{
    for (const TabWidgets &tab : m_tabs) {
        if (tab.category == category)
            return &tab;
    }

    return nullptr;
}
