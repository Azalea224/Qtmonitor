#include "gpupage.h"

#include <QActionGroup>
#include <QLabel>
#include <QMenu>
#include <QStackedWidget>

#include "../config.h"
#include "../formatting.h"
#include "../sampler.h"
#include "../settings.h"
#include "historygraph.h"
#include "resourcecolors.h"

namespace {

const QString kSecondGraphKey = QStringLiteral("Performance/gpuGraph");
constexpr int kHistorySeconds = 60;

// Negative readings mean the backend cannot measure that quantity at all.
QString formatOptional(double value, const QString &suffix, int decimals = 0)
{
    if (value < 0.0) {
        return QStringLiteral("—");
    }
    return QStringLiteral("%1%2").arg(value, 0, 'f', decimals).arg(suffix);
}

} // namespace

GpuPage::GpuPage(Sampler *sampler, const GpuDeviceInfo &device, const QString &title,
                 QWidget *parent)
    : ResourcePage(title, resourcecolors::gpu(), parent)
    , m_device(device)
{
    setDeviceName(m_device.name);

    if (!m_device.metricsAvailable) {
        addGraphHint(m_device.unavailableHint);
    } else {
        m_utilizationGraph = addGraph(tr("Overall utilization"));
        m_utilizationGraph->setYUnit(QStringLiteral("%"));
        m_utilizationGraph->setYMax(100.0);
        m_utilizationGraph->addSeries(tr("GPU"));

        // Every second graph is fed each tick, so switching shows history.
        m_secondStack = new QStackedWidget;
        m_secondStack->setMinimumHeight(170);
        m_secondStack->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(m_secondStack, &QWidget::customContextMenuRequested, this,
                &GpuPage::showGraphMenu);
        m_utilizationGraph->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(m_utilizationGraph, &QWidget::customContextMenuRequested, this,
                [this](const QPoint &position) {
                    showGraphMenu(m_secondStack->mapFromGlobal(
                        m_utilizationGraph->mapToGlobal(position)));
                });

        const auto makeGraph = [this](const QString &caption) {
            auto *graph = new HistoryGraph(caption, kHistorySeconds);
            graph->setDecorations(HistoryGraph::Caption);
            graph->setColor(color());
            graph->addSeries(caption);
            m_secondStack->addWidget(graph);
            return graph;
        };
        m_memoryGraph = makeGraph(tr("Memory usage"));
        if (m_device.memTotalBytes > 0) {
            const bool small = m_device.memTotalBytes < 2147483648ull;
            m_memoryDivisor = small ? 1048576.0 : 1073741824.0;
            m_memoryGraph->setYUnit(small ? QStringLiteral("MiB") : QStringLiteral("GiB"));
            m_memoryGraph->setYMax(m_device.memTotalBytes / m_memoryDivisor);
        }
        m_videoGraph = makeGraph(tr("Video engine"));
        m_videoGraph->setYUnit(QStringLiteral("%"));
        m_videoGraph->setYMax(100.0);
        m_powerGraph = makeGraph(tr("Power draw"));
        m_powerGraph->setYUnit(QStringLiteral("W"));
        m_powerGraph->setAutoScale(true, 50.0);
        addGraphWidget(m_secondStack, 1);

        // Integrated GPUs borrow system RAM and report no VRAM budget, so
        // they start on the video engine instead.
        const QString saved = config::store().value(kSecondGraphKey).toString();
        SecondGraph initial = m_device.memTotalBytes > 0 ? SecondGraph::Memory
                                                         : SecondGraph::Video;
        if (saved == QLatin1String("video")) {
            initial = SecondGraph::Video;
        } else if (saved == QLatin1String("power")) {
            initial = SecondGraph::Power;
        }
        showSecondGraph(initial);

        m_utilizationStat = addStat(tr("Utilization"));
        m_videoStat = addStat(tr("Video engine"));
        m_memoryStat = addStat(tr("Memory"));
        m_temperatureStat = addStat(tr("Temperature"));
        m_powerStat = addStat(tr("Power draw"));
        m_clockStat = addStat(tr("Clock speed"));
    }

    addDetail(tr("Driver"), m_device.driver);
    addDetail(tr("PCI address"), m_device.id);
    if (m_device.memTotalBytes > 0) {
        addDetail(tr("Memory"), formatting::bytes(m_device.memTotalBytes));
    }
    if (m_device.metricsAvailable) {
        m_fanValue = addDetail(tr("Fan"), QStringLiteral("—"));
    }

    connect(sampler, &Sampler::gpuSampled, this, &GpuPage::onGpuSample);
}

bool GpuPage::secondGraphAvailable(SecondGraph graph) const
{
    switch (graph) {
    case SecondGraph::Memory:
        return m_device.memTotalBytes > 0;
    case SecondGraph::Video:
        return m_seenVideo;
    case SecondGraph::Power:
        return m_seenPower;
    }
    return false;
}

void GpuPage::showSecondGraph(SecondGraph graph)
{
    m_second = graph;
    m_secondStack->setCurrentIndex(int(graph));
}

void GpuPage::setSecondGraph(SecondGraph graph)
{
    if (!m_secondStack) {
        return;
    }
    showSecondGraph(graph);
    static const char *const keys[] = {"memory", "video", "power"};
    config::store().setValue(kSecondGraphKey, QLatin1String(keys[int(graph)]));
}

void GpuPage::showGraphMenu(const QPoint &position)
{
    QMenu menu(this);
    QMenu *change = menu.addMenu(tr("Change second graph to"));
    auto *group = new QActionGroup(&menu);
    const auto add = [&](const QString &text, SecondGraph graph, bool available) {
        QAction *action = change->addAction(text);
        action->setCheckable(true);
        action->setChecked(graph == m_second);
        action->setEnabled(available);
        action->setData(int(graph));
        group->addAction(action);
    };
    add(tr("Memory usage"), SecondGraph::Memory, secondGraphAvailable(SecondGraph::Memory));
    add(tr("Video engine"), SecondGraph::Video, secondGraphAvailable(SecondGraph::Video));
    add(tr("Power draw"), SecondGraph::Power, secondGraphAvailable(SecondGraph::Power));

    if (QAction *chosen = menu.exec(m_secondStack->mapToGlobal(position));
        chosen && chosen->data().isValid()) {
        setSecondGraph(SecondGraph(chosen->data().toInt()));
    }
}

void GpuPage::onGpuSample(const QVector<GpuSnapshot> &snapshots)
{
    if (!m_device.metricsAvailable) {
        return;
    }
    for (const GpuSnapshot &snapshot : snapshots) {
        if (snapshot.id != m_device.id) {
            continue;
        }
        m_seenVideo = m_seenVideo || snapshot.videoPercent >= 0.0;
        m_seenPower = m_seenPower || snapshot.powerWatts >= 0.0;
        if (!m_sampled) {
            // The remembered choice is shared by every card; one this card
            // does not report would be a flat line whose own menu entry is
            // disabled. Show the first graph it does have, without
            // overwriting the remembered choice.
            m_sampled = true;
            if (!secondGraphAvailable(m_second)) {
                for (SecondGraph graph :
                     {SecondGraph::Memory, SecondGraph::Video, SecondGraph::Power}) {
                    if (secondGraphAvailable(graph)) {
                        showSecondGraph(graph);
                        break;
                    }
                }
            }
        }

        // A negative reading is "unmeasurable", which must not be plotted as
        // a dip to zero.
        m_utilizationGraph->pushValue(0, qMax(0.0, snapshot.busyPercent));
        m_memoryGraph->pushValue(0, snapshot.memUsedBytes / m_memoryDivisor);
        m_videoGraph->pushValue(0, qMax(0.0, snapshot.videoPercent));
        m_powerGraph->pushValue(0, qMax(0.0, snapshot.powerWatts));

        m_utilizationStat->setText(formatOptional(snapshot.busyPercent, QStringLiteral("%")));
        m_videoStat->setText(formatOptional(snapshot.videoPercent, QStringLiteral("%")));
        const quint64 total =
            snapshot.memTotalBytes > 0 ? snapshot.memTotalBytes : m_device.memTotalBytes;
        m_memoryStat->setText(total > 0 ? tr("%1 / %2")
                                              .arg(formatting::bytes(snapshot.memUsedBytes),
                                                   formatting::bytes(total))
                                        : formatting::bytes(snapshot.memUsedBytes));
        m_temperatureStat->setText(
            snapshot.temperatureC < 0.0
                ? QStringLiteral("—")
                : Settings::instance().formatTemperature(snapshot.temperatureC));
        m_powerStat->setText(formatOptional(snapshot.powerWatts, QStringLiteral(" W"), 1));
        m_clockStat->setText(formatOptional(snapshot.clockMhz, QStringLiteral(" MHz")));
        m_fanValue->setText(formatOptional(snapshot.fanPercent, QStringLiteral("%")));
        return;
    }
}
