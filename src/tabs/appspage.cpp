#include "appspage.h"

#include <QAction>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QMenu>
#include <QMessageBox>
#include <QPoint>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

#include "../config.h"
#include "../headerbar.h"
#include "../processmodel.h"
#include "../providers/processcontrol.h"
#include "../sampler.h"
#include "../settings.h"
#include "appinspector.h"
#include "framedtree.h"
#include "viewheading.h"

namespace {

const QString kHeaderStateKey = QStringLiteral("Apps/headerState");
// The Processes tab's layout, saved before the columns changed; it can no
// longer be restored onto the new ones.
const QString kOldHeaderStateKey = QStringLiteral("Processes/headerState");

bool isGpuColumn(ProcessModel::Column column)
{
    return column == ProcessModel::GpuCompute || column == ProcessModel::GpuMemory
        || column == ProcessModel::GpuVideo;
}

// A tooltip as rich text, which Qt wraps; plain text is drawn as one line
// however long it is.
QString wrapped(const QString &text)
{
    return QStringLiteral("<qt>%1</qt>")
        .arg(text.toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br>")));
}

} // namespace

AppsPage::AppsPage(Sampler *sampler, QWidget *parent)
    : QWidget(parent)
    , m_sampler(sampler)
    , m_model(new ProcessModel(this))
    , m_proxy(new ProcessFilterProxy(this))
    , m_heading(new ViewHeading(this))
    , m_tree(new FramedTree(ProcessModel::TotalRole, this))
{
    const QVector<GpuDeviceInfo> gpus = sampler->gpus().devices();
    m_gpuMetricsAvailable =
        std::any_of(gpus.cbegin(), gpus.cend(),
                    [](const GpuDeviceInfo &gpu) { return gpu.metricsAvailable; });

    m_proxy->setSourceModel(m_model);

    m_collapseButton = m_heading->addButton(tr("Collapse All"),
                                            tr("Collapse every app and process group"));
    // Real signal names in the tooltips: the distinction is meaningful.
    m_stopButton = m_heading->addButton(
        tr("Stop"), tr("Ask the selected app or process to quit (SIGTERM)"));
    m_forceStopButton = m_heading->addButton(
        tr("Force Stop"), tr("End the selected app or process immediately (SIGKILL)"));
    m_detailsButton = m_heading->addButton(
        tr("Details"), tr("Show the selected app's processes and resource use"));
    m_heading->setTitle(tr("%n Running App(s)", "", 0));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 12, 16, 16);
    layout->setSpacing(12);
    layout->addWidget(m_heading);
    layout->addWidget(m_tree, 1);

    FramedTreeView *view = m_tree->view();
    m_tree->delegate()->setSectionRows(true);
    m_tree->delegate()->setIconRole(ProcessModel::IconNameRole,
                                    QIcon(QStringLiteral(":/icons/applications-other.svg")));
    view->setModel(m_proxy);
    view->setSectionRows(true);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setSortingEnabled(true);
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    view->sortByColumn(ProcessModel::Cpu, Qt::DescendingOrder);
    QHeaderView *header = view->header();
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    header->setSectionsMovable(true);
    header->setStretchLastSection(false);
    header->setSectionResizeMode(QHeaderView::Interactive);

    // Sections are always open. The proxy drops a section while nothing in
    // it matches and adds it back later, closed, so re-open on every change.
    const auto reopen = [view] { view->expandSections(); };
    connect(m_proxy, &QAbstractItemModel::rowsInserted, view, reopen, Qt::QueuedConnection);
    connect(m_proxy, &QAbstractItemModel::layoutChanged, view, reopen, Qt::QueuedConnection);
    connect(m_proxy, &QAbstractItemModel::modelReset, view, reopen, Qt::QueuedConnection);

    connect(m_collapseButton, &PillButton::clicked, view, &FramedTreeView::collapseGroups);
    connect(m_stopButton, &PillButton::clicked, this,
            [this] { signalSelected(processcontrol::Signal::Term); });
    connect(m_forceStopButton, &PillButton::clicked, this,
            [this] { signalSelected(processcontrol::Signal::Kill); });
    connect(m_detailsButton, &PillButton::clicked, this, &AppsPage::showDetails);
    connect(view, &QWidget::customContextMenuRequested, this, &AppsPage::showRowMenu);
    connect(header, &QWidget::customContextMenuRequested, this, &AppsPage::showHeaderMenu);
    connect(view->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            &AppsPage::updateActions);

    connect(sampler, &Sampler::processesSampled, this, &AppsPage::onProcessesSampled);

    // The kernel-thread preference lives in the settings dialog.
    m_proxy->setShowKernelThreads(Settings::instance().showKernelThreads());
    connect(&Settings::instance(), &Settings::showKernelThreadsChanged, m_proxy,
            &ProcessFilterProxy::setShowKernelThreads);

    restoreColumnState();
    // Applied after restoreState(), which would otherwise overwrite it. Name
    // soaks up the leftover width so the table has no dead space on the
    // right whichever columns are enabled, but keeps room for an app name.
    view->setStretchColumn(ProcessModel::Name, 240);

    updateActions();
}

AppsPage::~AppsPage()
{
    saveColumnState();
}

void AppsPage::restoreColumnState()
{
    config::store().remove(kOldHeaderStateKey);
    FramedTreeView *view = m_tree->view();
    const QByteArray state = config::store().value(kHeaderStateKey).toByteArray();
    // restoreState() also carries hidden sections, widths, visual order and
    // the sort indicator, so it covers the whole column configuration.
    if (!state.isEmpty() && view->header()->restoreState(state)
        && view->header()->count() == ProcessModel::ColumnCount) {
        return;
    }

    for (int column = 0; column < ProcessModel::ColumnCount; ++column) {
        const auto typed = static_cast<ProcessModel::Column>(column);
        // With nothing to attribute GPU use, those columns would be all
        // dashes, so they start hidden there.
        const bool hidden = ProcessModel::columnHiddenByDefault(typed)
            || (!m_gpuMetricsAvailable && isGpuColumn(typed));
        view->setColumnHidden(column, hidden);
        // Wide enough for the title and its sort chevron, so no header
        // starts out elided.
        const int fallback = typed == ProcessModel::Name ? 280
            : typed == ProcessModel::Pid                 ? 80
                                                         : 110;
        view->setColumnWidth(column, qMax(fallback, view->header()->sectionSizeHint(column)));
    }
}

void AppsPage::saveColumnState()
{
    config::store().setValue(kHeaderStateKey, m_tree->view()->header()->saveState());
}

void AppsPage::onProcessesSampled(const ProcessSnapshot &snapshot)
{
    m_lastSnapshot = snapshot;
    m_model->setSnapshot(snapshot);

    int processes = m_model->processCount();
    if (!m_proxy->showKernelThreads()) {
        processes -= snapshot.kernelThreadCount;
    }
    m_heading->setTitle(tr("%n Running App(s)", "", m_model->appCount()));
    m_heading->setSubtitle(tr("%n Running Process(es)", "", processes));
    // An app's main process can change between ticks.
    updateActions();
}

AppsPage::Target AppsPage::selectedTarget() const
{
    Target target;
    const QModelIndex index = m_tree->view()->currentIndex();
    if (!index.isValid()) {
        return target;
    }
    const QModelIndex name = index.siblingAtColumn(ProcessModel::Name);
    target.kind = name.data(ProcessModel::RowKindRole).toInt();
    target.pid = name.data(ProcessModel::PidRole).toInt();
    target.startTicks = name.data(ProcessModel::StartTicksRole).toULongLong();
    // Only an app row stands for the whole app; a process row inside one is
    // inspected (and signalled) as that process.
    if (target.kind == ProcessModel::AppRow) {
        target.appId = name.data(ProcessModel::AppIdRole).toString();
    }
    target.name = name.data(Qt::DisplayRole).toString();
    return target;
}

void AppsPage::updateActions()
{
    const Target target = selectedTarget();
    const bool signallable = target.pid > 0;
    m_stopButton->setEnabled(signallable);
    m_forceStopButton->setEnabled(signallable);
    m_detailsButton->setEnabled(signallable
                                && (target.kind == ProcessModel::AppRow
                                    || target.kind == ProcessModel::ProcessRow));
}

void AppsPage::escalate(int pid, quint64 startTicks, const QString &name,
                        processcontrol::Signal signal)
{
    const QString signalName = processcontrol::signalName(signal);

    if (!processcontrol::privilegedBackendAvailable()) {
        QMessageBox::information(
            this, tr("Authentication unavailable"),
            tr("%1 belongs to another user, so signalling it requires "
               "authorization.\n\npkexec was not found. Install polkit "
               "to enable this.")
                .arg(name));
        return;
    }

    // No extra confirmation here: the user already confirmed the signal, and
    // polkit's own dialog states which action is being authorized. Asking
    // twice before the password prompt is just dialog fatigue.
    processcontrol::sendPrivileged(
        pid, signal, startTicks, this,
        [this, name, pid, signalName](const processcontrol::PrivilegedOutcome &outcome) {
            if (outcome.succeeded) {
                return; // the row disappears on the next sample
            }
            if (!outcome.authorized) {
                // Cancelling is a deliberate choice, not an error worth a
                // warning dialog.
                return;
            }
            QMessageBox::warning(
                this, tr("Could not signal process"),
                outcome.message.isEmpty()
                    ? tr("Sending %1 to %2 (PID %3) failed.")
                          .arg(signalName, name).arg(pid)
                    : outcome.message);
        });
}

void AppsPage::showHeaderMenu(const QPoint &pos)
{
    FramedTreeView *view = m_tree->view();
    QMenu menu(this);
    // Resting the pointer on a column says what its values mean. A menu
    // shows no tooltips unless asked to.
    menu.setToolTipsVisible(true);
    menu.addSection(tr("Columns"));

    for (int column = 0; column < ProcessModel::ColumnCount; ++column) {
        const auto typed = static_cast<ProcessModel::Column>(column);
        QString title = ProcessModel::columnTitle(typed);
        // Say up front when enabling a column would only produce dashes.
        if (!m_gpuMetricsAvailable && isGpuColumn(typed)) {
            title += tr(" (no GPU detected)");
        }
        QAction *action = menu.addAction(title);
        action->setToolTip(wrapped(ProcessModel::columnDescription(typed)));
        action->setCheckable(true);
        action->setChecked(!view->isColumnHidden(column));
        // The Name column is the row's identity; hiding it leaves an
        // unreadable table.
        action->setEnabled(typed != ProcessModel::Name);
        connect(action, &QAction::toggled, this,
                [view, column](bool visible) { view->setColumnHidden(column, !visible); });
    }

    menu.exec(view->header()->mapToGlobal(pos));
}

void AppsPage::showRowMenu(const QPoint &pos)
{
    const Target target = selectedTarget();
    if (target.pid <= 0) {
        return;
    }

    QMenu menu(this);
    menu.setToolTipsVisible(true);
    QAction *stop = menu.addAction(tr("Stop (SIGTERM)"));
    QAction *forceStop = menu.addAction(tr("Force Stop (SIGKILL)"));
    menu.addSeparator();
    QAction *details = menu.addAction(tr("Details"));
    details->setEnabled(m_detailsButton->isEnabled());
    // The same words as on the buttons above the list.
    stop->setToolTip(m_stopButton->toolTip());
    forceStop->setToolTip(m_forceStopButton->toolTip());
    details->setToolTip(m_detailsButton->toolTip());

    const QAction *chosen = menu.exec(m_tree->view()->viewport()->mapToGlobal(pos));
    if (chosen == stop) {
        signalSelected(processcontrol::Signal::Term);
    } else if (chosen == forceStop) {
        signalSelected(processcontrol::Signal::Kill);
    } else if (chosen == details) {
        showDetails();
    }
}

void AppsPage::signalSelected(processcontrol::Signal signal)
{
    const Target target = selectedTarget();
    if (target.pid <= 0) {
        return;
    }
    const bool kill = signal == processcontrol::Signal::Kill;
    // An app is signalled through its main process, and the dialog says so:
    // its other processes are expected to follow it, not signalled one by one.
    const QString subject = target.kind == ProcessModel::AppRow
        ? tr("%1's main process (PID %2)").arg(target.name).arg(target.pid)
        : tr("%1 (PID %2)").arg(target.name).arg(target.pid);
    const QString question = kill
        ? tr("Send SIGKILL to %1?\n\nIt is ended immediately and cannot save "
             "its work or clean up.")
              .arg(subject)
        : tr("Send SIGTERM to %1?\n\nIt is asked to shut down and may save "
             "its work first.")
              .arg(subject);
    const QString title = kill ? tr("Force Stop") : tr("Stop");
    if (QMessageBox::question(this, title, question, QMessageBox::Yes | QMessageBox::Cancel,
                              QMessageBox::Cancel)
        != QMessageBox::Yes) {
        return;
    }

    const processcontrol::Result result = processcontrol::send(target.pid, signal);
    if (result == processcontrol::Result::NotPermitted) {
        escalate(target.pid, target.startTicks, target.name, signal);
        return;
    }
    if (result != processcontrol::Result::Ok) {
        QMessageBox::warning(this, title, processcontrol::describe(result));
        return;
    }
    if (!kill) {
        requestKillAfterTerm(target.pid, target.name);
    }
}

void AppsPage::requestKillAfterTerm(int pid, const QString &name)
{
    // `this` as the context object cancels the callback if the page goes
    // away while the grace period is running.
    QTimer::singleShot(kTermGraceMsec, this, [this, pid, name] {
        if (!processcontrol::exists(pid)) {
            return; // SIGTERM worked
        }
        if (processcontrol::isZombie(pid)) {
            // SIGKILL would be silently useless here, so say what is
            // actually going on instead of offering it.
            QMessageBox::information(
                this, tr("Process already exited"),
                tr("%1 (PID %2) has exited but is still listed as a zombie, "
                   "because its parent has not collected its exit status.\n\n"
                   "It uses no CPU or memory and cannot be killed — it "
                   "disappears when the parent reaps it or itself exits.")
                    .arg(name).arg(pid));
            return;
        }
        if (QMessageBox::question(
                this, tr("Process still running"),
                tr("%1 (PID %2) has not exited %3 seconds after SIGTERM.\n\n"
                   "Send SIGKILL to force it to stop?")
                    .arg(name).arg(pid).arg(kTermGraceMsec / 1000),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
            != QMessageBox::Yes) {
            return;
        }
        const processcontrol::Result result =
            processcontrol::send(pid, processcontrol::Signal::Kill);
        if (result != processcontrol::Result::Ok
            && result != processcontrol::Result::NoSuchProcess) {
            QMessageBox::warning(this, tr("Force Stop"), processcontrol::describe(result));
        }
    });
}

void AppsPage::showDetails()
{
    const Target target = selectedTarget();
    if (!m_detailsButton->isEnabled() || target.pid <= 0) {
        return;
    }
    AppInspector inspector(m_sampler, m_lastSnapshot, target.appId, target.pid,
                           target.startTicks, this);
    inspector.exec();
}

void AppsPage::setSearchText(const QString &text)
{
    m_proxy->setSearchText(text);
    m_tree->view()->expandSections();
}

QString AppsPage::searchPlaceholder() const
{
    return tr("Search by name, PID, user or command line");
}
