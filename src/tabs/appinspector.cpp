#include "appinspector.h"

#include <QDateTime>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPlainTextEdit>
#include <QTabWidget>
#include <QSet>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <unistd.h>

#include <algorithm>

#include "../formatting.h"
#include "../providers/processdetails.h"
#include "../sampler.h"
#include "framedtree.h"
#include "theming.h"

namespace {

constexpr int kProcessesStat = -1;
constexpr int kIconSize = 48;

enum TreeColumn { TreeName, TreePid, TreeCpu, TreeMemory, TreeThreads, TreeColumnCount };

QLabel *selectableLabel(QWidget *parent)
{
    auto *label = new QLabel(parent);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

} // namespace

AppInspector::AppInspector(Sampler *sampler, const ProcessSnapshot &snapshot,
                           const QString &appId, int pid, quint64 startTicks,
                           QWidget *parent)
    : QDialog(parent)
    , m_appId(appId)
    , m_pid(pid)
    , m_startTicks(startTicks)
    , m_icon(new QLabel(this))
    , m_title(new QLabel(this))
    , m_subtitle(new QLabel(this))
    , m_tree(new QTreeWidget(this))
{
    setWindowTitle(tr("Details"));
    setModal(true);
    resize(780, 600);

    m_title->setFont(theming::title3Font(font()));
    m_title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    theming::markSecondary(m_subtitle, palette());

    auto *titles = new QVBoxLayout;
    titles->setSpacing(2);
    titles->addStretch(1);
    titles->addWidget(m_title);
    titles->addWidget(m_subtitle);
    titles->addStretch(1);
    auto *top = new QHBoxLayout;
    top->setSpacing(12);
    top->addWidget(m_icon);
    top->addLayout(titles, 1);

    // Aggregate use: the figure no other view can give.
    auto *statsHeading = new QLabel(tr("Resource use, all processes"), this);
    statsHeading->setFont(theming::headingFont(font()));
    auto *stats = new QGridLayout;
    stats->setHorizontalSpacing(24);
    stats->setVerticalSpacing(8);
    int statIndex = 0;
    for (const ProcessModel::Column column :
         {ProcessModel::Cpu, ProcessModel::Memory, ProcessModel::SharedMemory,
          ProcessModel::DiskRead, ProcessModel::DiskWrite, ProcessModel::GpuCompute,
          ProcessModel::GpuMemory, ProcessModel::Threads}) {
        m_stats.insert(column, addStat(stats, statIndex++, ProcessModel::columnTitle(column)));
    }
    m_stats.insert(kProcessesStat, addStat(stats, statIndex++, tr("Processes")));

    // Main process and the process tree share the remaining height as tabs;
    // stacked, neither had room on a laptop-sized screen.
    auto *tabs = new QTabWidget(this);
    tabs->setDocumentMode(true);
    auto *mainPage = new QWidget(tabs);
    auto *details = new QGridLayout(mainPage);
    details->setContentsMargins(4, 10, 4, 4);
    details->setHorizontalSpacing(16);
    details->setVerticalSpacing(4);
    details->setColumnStretch(1, 1);
    m_pidValue = addDetail(details, tr("PID"));
    m_parentValue = addDetail(details, tr("Parent"));
    m_userValue = addDetail(details, tr("User"));
    m_stateValue = addDetail(details, tr("State"));
    m_startedValue = addDetail(details, tr("Started"));
    m_exeValue = addDetail(details, tr("Executable"));
    m_cwdValue = addDetail(details, tr("Working directory"));
    m_oomValue = addDetail(details, tr("OOM score"));
    m_cgroupValue = addDetail(details, tr("Control group"));
    // The command line is long and unbreakable: a wrapped QLabel would be
    // clipped to one line in a grid, so it gets a small read-only editor.
    auto *commandKey = new QLabel(tr("Command line"), mainPage);
    theming::markSecondary(commandKey, palette());
    m_command = new QPlainTextEdit(mainPage);
    m_command->setReadOnly(true);
    m_command->setFixedHeight(QFontMetrics(font()).lineSpacing() * 3 + 12);
    const int commandRow = details->rowCount();
    details->addWidget(commandKey, commandRow, 0, Qt::AlignTop);
    details->addWidget(m_command, commandRow, 1);
    details->setRowStretch(details->rowCount(), 1);
    tabs->addTab(mainPage, tr("Main process"));
    tabs->addTab(m_tree, tr("Processes"));
    m_tree->setColumnCount(TreeColumnCount);
    m_tree->setHeaderLabels({tr("Name"), tr("PID"), tr("CPU"), tr("Memory"), tr("Threads")});
    m_tree->setRootIsDecorated(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setSelectionMode(QAbstractItemView::NoSelection);
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(TreeName, QHeaderView::Stretch);
    for (int column = TreePid; column < TreeColumnCount; ++column) {
        m_tree->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
        m_tree->headerItem()->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
    }

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 18, 18, 12);
    layout->setSpacing(10);
    layout->addLayout(top);
    layout->addSpacing(4);
    layout->addWidget(statsHeading);
    layout->addLayout(stats);
    layout->addSpacing(4);
    layout->addWidget(tabs, 1);
    layout->addWidget(buttons);

    onProcessesSampled(snapshot);
    connect(sampler, &Sampler::processesSampled, this, &AppInspector::onProcessesSampled);
}

QLabel *AppInspector::addStat(QGridLayout *grid, int index, const QString &caption)
{
    constexpr int kColumns = 5;
    auto *box = new QVBoxLayout;
    box->setSpacing(0);
    auto *captionLabel = new QLabel(caption, this);
    captionLabel->setFont(theming::captionFont(font()));
    theming::markSecondary(captionLabel, palette());
    auto *value = selectableLabel(this);
    value->setFont(theming::title3Font(font()));
    value->setText(QStringLiteral("—"));
    box->addWidget(captionLabel);
    box->addWidget(value);
    grid->addLayout(box, index / kColumns, index % kColumns);
    return value;
}

QLabel *AppInspector::addDetail(QGridLayout *grid, const QString &key)
{
    const int row = grid->rowCount();
    auto *keyLabel = new QLabel(key, this);
    theming::markSecondary(keyLabel, palette());
    auto *value = selectableLabel(this);
    value->setText(QStringLiteral("—"));
    // Long paths are elided by the width they get, not wrapped (see above);
    // the full text stays selectable and in the tooltip.
    value->setMinimumWidth(1);
    grid->addWidget(keyLabel, row, 0);
    grid->addWidget(value, row, 1);
    return value;
}

QVector<ProcessInfo> AppInspector::membersOf(const ProcessSnapshot &snapshot, int *main) const
{
    QVector<ProcessInfo> members;
    *main = -1;

    if (!m_appId.isEmpty()) {
        for (const ProcessInfo &p : snapshot.processes) {
            if (p.appId == m_appId) {
                members.append(p);
            }
        }
        // As in the model: the earliest-started root, else the earliest.
        for (int i = 0; i < members.size(); ++i) {
            if (*main < 0) {
                *main = i;
                continue;
            }
            const ProcessInfo &p = members.at(i);
            const ProcessInfo &best = members.at(*main);
            if (p.isAppRoot != best.isAppRoot ? p.isAppRoot : p.startTicks < best.startTicks) {
                *main = i;
            }
        }
        return members;
    }

    // A lone process and everything it spawned, found through ppid.
    const auto subject = std::find_if(
        snapshot.processes.cbegin(), snapshot.processes.cend(),
        [this](const ProcessInfo &p) { return p.pid == m_pid && p.startTicks == m_startTicks; });
    if (subject == snapshot.processes.cend()) {
        return members;
    }
    QHash<int, QVector<int>> children;
    for (int i = 0; i < snapshot.processes.size(); ++i) {
        children[snapshot.processes.at(i).ppid].append(i);
    }
    members.append(*subject);
    *main = 0;
    for (int next = 0; next < members.size(); ++next) {
        for (const int child : children.value(members.at(next).pid)) {
            members.append(snapshot.processes.at(child));
        }
    }
    return members;
}

void AppInspector::onProcessesSampled(const ProcessSnapshot &snapshot)
{
    if (m_ended) {
        return;
    }
    int main = -1;
    const QVector<ProcessInfo> members = membersOf(snapshot, &main);
    if (main < 0) {
        showEnded();
        return;
    }
    showMain(members.at(main), snapshot);
    showTotals(members);
    showTree(members, members.at(main).pid);
}

void AppInspector::showMain(const ProcessInfo &main, const ProcessSnapshot &snapshot)
{
    const bool app = !m_appId.isEmpty();
    const QString title = app && !main.appName.isEmpty() ? main.appName : main.name;
    m_title->setText(title);
    setWindowTitle(tr("Details — %1").arg(title));
    if (m_icon->pixmap().isNull()) {
        const QIcon fallback(QStringLiteral(":/icons/applications-other.svg"));
        const QIcon icon = app ? resolveIcon(main.appIcon, fallback) : fallback;
        m_icon->setPixmap(icon.pixmap(kIconSize, kIconSize, QIcon::Normal));
    }

    const bool ownProcess = main.uid == getuid();
    // The reason behind every "—" in this pane: another user's /proc entries
    // are mostly closed to us, and that is the usual cause.
    const QString unreadable = ownProcess ? tr("— (not readable)")
                                          : tr("— (owned by another user)");

    m_pidValue->setText(QString::number(main.pid));
    const auto parent = std::find_if(snapshot.processes.cbegin(), snapshot.processes.cend(),
                                     [&main](const ProcessInfo &p) { return p.pid == main.ppid; });
    m_parentValue->setText(parent == snapshot.processes.cend()
                               ? QString::number(main.ppid)
                               : tr("%1 (PID %2)").arg(parent->name).arg(main.ppid));
    m_userValue->setText(main.user);
    m_stateValue->setText(tr("%1, nice %2").arg(ProcessModel::describeState(main.state))
                              .arg(main.nice));

    const procdetails::Details details =
        procdetails::read(QString(), main.pid, main.startTicks, sysconf(_SC_CLK_TCK));
    m_startedValue->setText(
        details.startedSecsSinceEpoch < 0
            ? unreadable
            : QLocale().toString(QDateTime::fromSecsSinceEpoch(details.startedSecsSinceEpoch),
                                 QLocale::ShortFormat));

    const auto setPath = [](QLabel *label, const QString &text) {
        label->setText(text);
        label->setToolTip(text);
    };
    setPath(m_exeValue, main.exe.isEmpty() ? unreadable : main.exe);
    setPath(m_cwdValue, details.cwdReadable ? details.cwd : unreadable);
    m_oomValue->setText(details.oomReadable ? tr("%1 (adjustment %2)")
                                                  .arg(details.oomScore)
                                                  .arg(details.oomScoreAdj)
                                            : unreadable);
    setPath(m_cgroupValue, details.cgroupPath.isEmpty() ? unreadable : details.cgroupPath);

    const QString command = main.command.isEmpty() ? unreadable : main.command;
    if (m_command->toPlainText() != command) {
        m_command->setPlainText(command); // only on change: keeps a selection
    }
}

void AppInspector::showTotals(const QVector<ProcessInfo> &members)
{
    ProcessModel::Totals totals;
    for (const ProcessInfo &p : members) {
        totals.add(p);
    }
    for (auto it = m_stats.cbegin(); it != m_stats.cend(); ++it) {
        it.value()->setText(
            it.key() == kProcessesStat
                ? QString::number(members.size())
                : ProcessModel::formatTotal(totals, static_cast<ProcessModel::Column>(it.key())));
    }
    m_subtitle->setText(m_appId.isEmpty()
                            ? tr("Process and its descendants · %n process(es)", "",
                                 members.size())
                            : tr("Application · %n process(es)", "", members.size()));
}

void AppInspector::showTree(const QVector<ProcessInfo> &members, int mainPid)
{
    QVector<QPair<int, int>> shape;
    shape.reserve(members.size());
    QSet<int> pids;
    for (const ProcessInfo &p : members) {
        pids.insert(p.pid);
    }
    for (const ProcessInfo &p : members) {
        // A parent outside the subject makes the row top-level.
        shape.append({p.pid, pids.contains(p.ppid) && p.pid != mainPid ? p.ppid : 0});
    }
    std::sort(shape.begin(), shape.end());

    if (shape != m_shape) {
        m_shape = shape;
        m_tree->clear();
        m_items.clear();
        // Main process first, then the rest in pid order; parents are
        // created before children because a pid list is walked repeatedly
        // until every row is placed.
        QVector<QPair<int, int>> pending = shape;
        std::stable_partition(pending.begin(), pending.end(),
                              [mainPid](const QPair<int, int> &row) { return row.first == mainPid; });
        while (!pending.isEmpty()) {
            const int before = pending.size();
            for (int i = 0; i < pending.size();) {
                const auto [pid, ppid] = pending.at(i);
                QTreeWidgetItem *parent = ppid ? m_items.value(ppid) : nullptr;
                if (ppid && !parent) {
                    ++i;
                    continue;
                }
                auto *item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_tree);
                for (int column = TreePid; column < TreeColumnCount; ++column) {
                    item->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
                }
                m_items.insert(pid, item);
                pending.removeAt(i);
            }
            if (pending.size() == before) {
                break; // a cycle cannot happen in ppid, but never spin
            }
        }
        m_tree->expandAll();
    }

    for (const ProcessInfo &p : members) {
        QTreeWidgetItem *item = m_items.value(p.pid);
        if (!item) {
            continue;
        }
        item->setText(TreeName, p.name);
        item->setToolTip(TreeName, p.command);
        item->setText(TreePid, QString::number(p.pid));
        item->setText(TreeCpu, QStringLiteral("%1%").arg(p.cpuPercent, 0, 'f', 1));
        item->setText(TreeMemory, formatting::bytes(p.rssBytes));
        item->setText(TreeThreads, QString::number(p.threads));
        QFont font = item->font(TreeName);
        font.setBold(p.pid == mainPid);
        item->setFont(TreeName, font);
    }
}

void AppInspector::showEnded()
{
    m_ended = true;
    m_subtitle->setText(m_appId.isEmpty() ? tr("This process has exited.")
                                          : tr("This app is no longer running."));
    for (QLabel *stat : std::as_const(m_stats)) {
        stat->setText(QStringLiteral("—"));
    }
    m_tree->clear();
    m_items.clear();
    m_shape.clear();
}
