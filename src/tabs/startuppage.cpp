#include "startuppage.h"

#include <QCoreApplication>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QMessageBox>
#include <QShowEvent>
#include <QVBoxLayout>

#include "../headerbar.h"
#include "framedtree.h"
#include "viewheading.h"

namespace {

QString describeKind(StartupEntry::Kind kind)
{
    switch (kind) {
    case StartupEntry::Kind::XdgAutostart:
        return QCoreApplication::translate("StartupModel", "Autostart");
    case StartupEntry::Kind::SystemdUser:
        return QCoreApplication::translate("StartupModel", "User service");
    }
    return {};
}

QString describeStatus(const StartupEntry &entry)
{
    switch (entry.status) {
    case StartupEntry::Status::Enabled:
        return QCoreApplication::translate("StartupModel", "Enabled");
    case StartupEntry::Status::Disabled:
        return QCoreApplication::translate("StartupModel", "Disabled");
    case StartupEntry::Status::OtherDesktop:
        return QCoreApplication::translate("StartupModel", "Other desktop");
    case StartupEntry::Status::Missing:
        return QCoreApplication::translate("StartupModel", "Program missing");
    }
    return {};
}

} // namespace

StartupModel::StartupModel(QObject *parent)
    : QAbstractTableModel(parent)
{
}

int StartupModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

int StartupModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

const StartupEntry *StartupModel::entryAt(int row) const
{
    if (row < 0 || row >= m_rows.size()) {
        return nullptr;
    }
    return &m_rows.at(row);
}

void StartupModel::setEntries(const QVector<StartupEntry> &entries)
{
    beginResetModel();
    m_rows = entries;
    endResetModel();
}

QVariant StartupModel::headerData(int section, Qt::Orientation orientation,
                                  int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    switch (static_cast<Column>(section)) {
    case Name:
        return tr("Name");
    case Kind:
        return tr("Type");
    case Status:
        return tr("Status");
    case Detail:
        return tr("Details");
    case ColumnCount:
        break;
    }
    return {};
}

QVariant StartupModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size()) {
        return {};
    }

    const StartupEntry &entry = m_rows.at(index.row());
    const auto column = static_cast<Column>(index.column());

    if (role == EnabledRole) {
        return entry.isEnabled();
    }

    if (role == Qt::ToolTipRole) {
        QString tip = entry.sourcePath.isEmpty() ? entry.id : entry.sourcePath;
        if (!entry.command.isEmpty()) {
            tip += QStringLiteral("\n%1").arg(entry.command);
        }
        if (entry.status == StartupEntry::Status::OtherDesktop) {
            tip += tr("\nRuns only on: %1").arg(entry.desktopRestriction);
        }
        return tip;
    }

    if (role != Qt::DisplayRole && role != SortRole) {
        return {};
    }

    switch (column) {
    case Name:
        return entry.name;
    case Kind:
        return describeKind(entry.kind);
    case Status:
        return describeStatus(entry);
    case Detail:
        if (entry.status == StartupEntry::Status::OtherDesktop) {
            return tr("Only on %1").arg(entry.desktopRestriction);
        }
        if (!entry.description.isEmpty()) {
            return entry.description;
        }
        return entry.command;
    case ColumnCount:
        break;
    }
    return {};
}

StartupPage::StartupPage(QWidget *parent)
    : QWidget(parent)
    , m_model(new StartupModel(this))
    , m_proxy(new QSortFilterProxyModel(this))
    , m_heading(new ViewHeading(this))
    , m_tree(new FramedTree(-1, this))
{
    m_proxy->setSourceModel(m_model);
    m_proxy->setSortRole(StartupModel::SortRole);
    m_proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setFilterKeyColumn(-1); // match against every column

    m_toggleButton = m_heading->addButton(
        tr("Enable"), tr("Enable or disable the selected item at login"));
    m_heading->setTitle(tr("Startup"));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 12, 16, 16);
    layout->setSpacing(12);
    layout->addWidget(m_heading);
    layout->addWidget(m_tree, 1);

    FramedTreeView *view = m_tree->view();
    view->setModel(m_proxy);
    view->setRootIsDecorated(false);
    view->setUniformRowHeights(true);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setSortingEnabled(true);
    view->sortByColumn(StartupModel::Name, Qt::AscendingOrder);
    view->header()->setSectionResizeMode(QHeaderView::Interactive);
    const int widths[] = {280, 130, 150, 0};
    for (int column = 0; column < StartupModel::Detail; ++column) {
        view->setColumnWidth(column, qMax(widths[column], view->header()->sectionSizeHint(column)));
    }
    // The detail (comment or command) is the longest value and takes the
    // rest of the width.
    view->setStretchColumn(StartupModel::Detail, 200);

    m_toggleButton->setEnabled(false);

    connect(m_toggleButton, &PillButton::clicked, this, &StartupPage::toggleSelected);
    connect(view->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this] { updateButton(); });
    connect(view, &QAbstractItemView::doubleClicked, this, [this] { toggleSelected(); });
}

void StartupPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    // Scanning spawns systemctl, so the first scan waits until the tab is
    // opened rather than running during startup. Later opens re-scan as well:
    // these entries are files anything can edit, and ~30ms on a tab switch
    // beats showing a list that quietly went stale.
    refresh();
}

const StartupEntry *StartupPage::selectedEntry() const
{
    const QModelIndex index = m_tree->view()->currentIndex();
    if (!index.isValid()) {
        return nullptr;
    }
    return m_model->entryAt(m_proxy->mapToSource(index).row());
}

void StartupPage::updateButton()
{
    const StartupEntry *entry = selectedEntry();
    if (!entry || !entry->toggleable()) {
        m_toggleButton->setEnabled(false);
        m_toggleButton->setText(tr("Enable"));
        return;
    }
    m_toggleButton->setEnabled(true);
    m_toggleButton->setText(entry->isEnabled() ? tr("Disable")
                                               : tr("Enable"));
}

void StartupPage::refresh()
{
    // Remember what was selected. The scan rebuilds every row, and losing the
    // selection leaves the toggle button inert immediately after a toggle,
    // which is precisely when it is about to be pressed again.
    QString selectedId;
    StartupEntry::Kind selectedKind = StartupEntry::Kind::XdgAutostart;
    if (const StartupEntry *entry = selectedEntry()) {
        selectedId = entry->id;
        selectedKind = entry->kind;
    }

    const QVector<StartupEntry> entries = m_provider.scan();
    m_model->setEntries(entries);

    int enabled = 0;
    int otherDesktop = 0;
    for (const StartupEntry &entry : entries) {
        if (entry.isEnabled()) {
            ++enabled;
        } else if (entry.status == StartupEntry::Status::OtherDesktop) {
            ++otherDesktop;
        }
    }

    m_heading->setTitle(tr("%n Startup Item(s)", "", entries.size()));
    QString text = tr("%n Enabled", "", enabled);
    if (otherDesktop > 0) {
        // Worth calling out on a non-Plasma, non-GNOME desktop, where a good
        // number of packaged autostart entries simply never fire.
        const QStringList desktops = StartupProvider::currentDesktops();
        text += QStringLiteral("  ·  ")
            + tr("%1 for other desktops (this is %2)")
                  .arg(otherDesktop)
                  .arg(desktops.isEmpty() ? tr("unset")
                                          : desktops.join(QLatin1Char('/')));
    }
    m_heading->setSubtitle(text);

    for (int row = 0; row < entries.size() && !selectedId.isEmpty(); ++row) {
        if (entries.at(row).id != selectedId || entries.at(row).kind != selectedKind) {
            continue;
        }
        const QModelIndex index = m_proxy->mapFromSource(m_model->index(row, 0));
        if (index.isValid()) {
            m_tree->view()->setCurrentIndex(index);
        }
        break;
    }

    updateButton();
}

void StartupPage::toggleSelected()
{
    const StartupEntry *entry = selectedEntry();
    if (!entry || !entry->toggleable()) {
        return;
    }

    // Copied before the scan below invalidates the pointer.
    const StartupEntry target = *entry;
    const bool enable = !target.isEnabled();

    const QString error = m_provider.setEnabled(target, enable);
    if (!error.isEmpty()) {
        QMessageBox::warning(
            this,
            enable ? tr("Could not enable") : tr("Could not disable"),
            (enable ? tr("%1 could not be enabled.\n\n%2")
                    : tr("%1 could not be disabled.\n\n%2"))
                .arg(target.name, error));
    }

    // Re-scan either way: on success it shows the new state, and on failure
    // it proves the entry really is unchanged.
    refresh();
}

void StartupPage::setSearchText(const QString &text)
{
    m_proxy->setFilterFixedString(text);
}

QString StartupPage::searchPlaceholder() const
{
    return tr("Search startup items");
}
