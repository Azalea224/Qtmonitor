#include "cpupage.h"

#include <QActionGroup>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QStackedWidget>
#include <QVBoxLayout>

#include "../config.h"
#include "../providers/hardwareinfo.h"
#include "../sampler.h"
#include "coregrid.h"
#include "historygraph.h"
#include "minigraph.h"
#include "resourcecolors.h"
#include "theming.h"

namespace {

const QString kGraphModeKey = QStringLiteral("Performance/cpuGraph");
constexpr int kHistorySeconds = 60;
constexpr int kCoreSpacing = 6;

// "1:04:21:33" for a day and a bit, "4:21:33" under a day, as Mission
// Center and Task Manager show it.
QString formatUptime(double seconds)
{
    if (seconds < 0.0) {
        return QStringLiteral("—");
    }
    const qint64 total = qint64(seconds);
    const qint64 days = total / 86400;
    const qint64 hours = (total / 3600) % 24;
    const QString clock = QStringLiteral("%1:%2:%3")
                              .arg(hours, days > 0 ? 2 : 1, 10, QLatin1Char('0'))
                              .arg((total / 60) % 60, 2, 10, QLatin1Char('0'))
                              .arg(total % 60, 2, 10, QLatin1Char('0'));
    return days > 0 ? QStringLiteral("%1:%2").arg(days).arg(clock) : clock;
}

QString formatCount(qint64 value)
{
    return value < 0 ? QStringLiteral("—") : QLocale().toString(value);
}

} // namespace

CpuPage::CpuPage(Sampler *sampler, QWidget *parent)
    : ResourcePage(tr("CPU"), resourcecolors::cpu(), parent)
    , m_graphStack(new QStackedWidget)
{
    const CpuStaticInfo info = loadCpuStaticInfo();
    setDeviceName(info.modelName);

    // Both views are fed every tick, so switching shows a full minute of
    // history rather than an empty graph.
    m_overallGraph = new HistoryGraph(tr("% Utilization"), kHistorySeconds);
    m_overallGraph->setDecorations(HistoryGraph::Caption);
    m_overallGraph->setColor(color());
    m_overallGraph->setYMax(100.0);
    m_overallGraph->setYUnit(QStringLiteral("%"));
    m_overallSeries = m_overallGraph->addSeries(tr("Utilization"));
    m_graphStack->addWidget(m_overallGraph);
    m_graphStack->addWidget(buildCoreView());
    m_graphStack->setMinimumHeight(220);
    m_graphStack->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_graphStack, &QWidget::customContextMenuRequested, this,
            &CpuPage::showGraphMenu);
    addGraphWidget(m_graphStack, 1);

    m_utilizationStat = addStat(tr("Utilization"));
    m_speedStat = addStat(tr("Speed"));
    m_processesStat = addStat(tr("Processes"));
    m_threadsStat = addStat(tr("Threads"));
    // Allocated file handles, from /proc/sys/fs/file-nr: the Linux figure
    // in the place Task Manager shows "Handles".
    m_openFilesStat = addStat(tr("Open files"));
    m_uptimeStat = addStat(tr("Up time"));

    if (info.maxFreqGhz > 0.0) {
        addDetail(tr("Max speed"), tr("%1 GHz").arg(info.maxFreqGhz, 0, 'f', 2));
    }
    m_logicalValue = addDetail(tr("Logical processors"), QStringLiteral("—"));
    addDetail(tr("Driver"), info.driver);
    m_governorValue = addDetail(tr("Governor"), info.governor);
    m_powerPrefValue = addDetail(tr("Power preference"), info.energyPreference);
    for (const auto &cache : info.caches) {
        addDetail(tr("%1 cache").arg(cache.first), cache.second);
    }
    // Wrapped in the column; separated by spaces so it can break anywhere.
    addDetail(tr("Instruction sets"), info.instructionSets.join(QLatin1Char(' ')), true);

    const QString saved = config::store().value(kGraphModeKey).toString();
    setGraphMode(saved == QLatin1String("logical") ? GraphMode::LogicalProcessors
                                                   : GraphMode::Overall);

    connect(sampler, &Sampler::cpuSampled, this, &CpuPage::onCpuSample);
}

QWidget *CpuPage::buildCoreView()
{
    m_coreView = new QWidget;
    auto *layout = new QVBoxLayout(m_coreView);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    auto *caption = new QLabel(tr("% Utilization of each logical processor"), m_coreView);
    caption->setFont(theming::captionFont(font()));
    markSecondary(caption);
    layout->addWidget(caption);

    m_coreGridHolder = new QWidget(m_coreView);
    m_coreGrid = new QGridLayout(m_coreGridHolder);
    m_coreGrid->setContentsMargins(0, 0, 0, 0);
    m_coreGrid->setSpacing(kCoreSpacing);
    // The column count follows the holder's size, so it is re-chosen on
    // every resize of it.
    m_coreGridHolder->installEventFilter(this);
    layout->addWidget(m_coreGridHolder, 1);
    return m_coreView;
}

void CpuPage::buildCoreGrid(int coreCount)
{
    if (coreCount <= 0 || !m_coreGraphs.isEmpty()) {
        return;
    }
    for (int i = 0; i < coreCount; ++i) {
        auto *graph = new MiniGraph(kHistorySeconds, m_coreGridHolder);
        graph->setColor(color());
        graph->setGridVisible(true);
        graph->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        // Small and the same in every layout: the minimum must not depend on
        // the column count, or a scroll bar appearing could flip the layout
        // back and forth. 128 threads in 16 columns still fit the default
        // window without scrolling sideways.
        graph->setMinimumSize(16, 16);
        graph->setToolTip(tr("CPU %1").arg(i));
        m_coreGraphs.append(graph);
    }
    arrangeCoreGrid();
}

void CpuPage::arrangeCoreGrid()
{
    if (m_coreGraphs.isEmpty()) {
        return;
    }
    const int columns = coregrid::columnsFor(m_coreGraphs.size(), m_coreGridHolder->width(),
                                             m_coreGridHolder->height(), kCoreSpacing,
                                             m_coreColumns);
    if (columns == m_coreColumns) {
        return;
    }
    m_coreColumns = columns;
    // The same graphs, moved: recreating them would throw their history away.
    for (MiniGraph *graph : std::as_const(m_coreGraphs)) {
        m_coreGrid->removeWidget(graph);
    }
    for (int i = 0; i < m_coreGraphs.size(); ++i) {
        m_coreGrid->addWidget(m_coreGraphs.at(i), i / columns, i % columns);
    }
}

bool CpuPage::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_coreGridHolder && event->type() == QEvent::Resize) {
        arrangeCoreGrid();
    }
    return ResourcePage::eventFilter(watched, event);
}

void CpuPage::setGraphMode(GraphMode mode)
{
    m_mode = mode;
    m_graphStack->setCurrentIndex(mode == GraphMode::Overall ? 0 : 1);
    config::store().setValue(kGraphModeKey, mode == GraphMode::Overall
                                                ? QStringLiteral("overall")
                                                : QStringLiteral("logical"));
}

void CpuPage::showGraphMenu(const QPoint &position)
{
    QMenu menu(this);
    QMenu *change = menu.addMenu(tr("Change graph to"));
    auto *group = new QActionGroup(&menu);
    QAction *overall = change->addAction(tr("Overall utilization"));
    QAction *logical = change->addAction(tr("Logical processors"));
    for (QAction *action : {overall, logical}) {
        action->setCheckable(true);
        group->addAction(action);
    }
    (m_mode == GraphMode::Overall ? overall : logical)->setChecked(true);

    QAction *chosen = menu.exec(m_graphStack->mapToGlobal(position));
    if (chosen == overall) {
        setGraphMode(GraphMode::Overall);
    } else if (chosen == logical) {
        setGraphMode(GraphMode::LogicalProcessors);
    }
}

void CpuPage::onCpuSample(const CpuSnapshot &snapshot)
{
    if (m_coreGraphs.isEmpty()) {
        buildCoreGrid(snapshot.coreCount);
    }
    for (int i = 0; i < snapshot.perCorePercents.size() && i < m_coreGraphs.size(); ++i) {
        m_coreGraphs.at(i)->pushValue(snapshot.perCorePercents.at(i));
    }
    m_overallGraph->pushValue(m_overallSeries, snapshot.totalPercent);

    m_utilizationStat->setText(
        tr("%1%").arg(QString::number(snapshot.totalPercent, 'f', 0)));
    m_speedStat->setText(tr("%1 GHz").arg(snapshot.currentFreqGhz, 0, 'f', 2));
    m_processesStat->setText(formatCount(snapshot.processCount));
    m_threadsStat->setText(formatCount(snapshot.threadCount));
    m_openFilesStat->setText(formatCount(snapshot.openFiles));
    m_uptimeStat->setText(formatUptime(snapshot.uptimeSeconds));
    if (m_logicalValue) {
        m_logicalValue->setText(QString::number(snapshot.coreCount));
    }

    // Governor and power preference can change at runtime.
    const CpuDynamicInfo dynamic = loadCpuDynamicInfo();
    if (m_governorValue && !dynamic.governor.isEmpty()) {
        m_governorValue->setText(dynamic.governor);
    }
    if (m_powerPrefValue && !dynamic.energyPreference.isEmpty()) {
        m_powerPrefValue->setText(dynamic.energyPreference);
    }
}
