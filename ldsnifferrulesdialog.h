#ifndef LDSNIFFERRULESDIALOG_H
#define LDSNIFFERRULESDIALOG_H

#include "ldsnifferrules.h"

#include <QDialog>

class QLabel;
class QPushButton;
class QTableWidget;
class QTabWidget;

class LdSnifferRulesDialog : public QDialog
{
    Q_OBJECT

public:
    explicit LdSnifferRulesDialog(const LdSnifferRules &rules, QWidget *parent = nullptr);

    LdSnifferRules rules() const;

private:
    enum class Category
    {
        FileSuffixes,
        HandledOutputOptions,
        KnownInputOrSearchOptions,
        HandledOutputPrefixes
    };

    struct TabWidgets
    {
        Category category = Category::FileSuffixes;
        QLabel *descriptionLabel = nullptr;
        QTableWidget *defaultsTable = nullptr;
        QTableWidget *customTable = nullptr;
        QPushButton *addButton = nullptr;
        QPushButton *editButton = nullptr;
        QPushButton *removeButton = nullptr;
    };

    void buildUi();
    TabWidgets createTab(Category category,
                         const QString &title,
                         const QString &description);
    QStringList builtInValues(Category category) const;
    QStringList customValues(Category category) const;
    void setCustomValues(Category category, const QStringList &values);
    QString normalizeEntry(Category category, const QString &value) const;
    QString categoryTitle(Category category) const;
    void populateTables();
    void populateTable(QTableWidget *table, const QStringList &values);
    void updateButtons();
    void addCustomEntry(Category category);
    void editCustomEntry(Category category);
    void removeCustomEntry(Category category);
    QString customSelectionValue(Category category) const;
    void saveAndAccept();
    void reloadFromDisk();
    void resetCustomAdditions();
    TabWidgets *tabForCategory(Category category);
    const TabWidgets *tabForCategory(Category category) const;

    LdSnifferRules m_rules;
    QList<TabWidgets> m_tabs;
    QTabWidget *m_tabWidget = nullptr;
    QLabel *m_rulesPathLabel = nullptr;
};

#endif // LDSNIFFERRULESDIALOG_H
