#pragma once

#include <QVector>

#include "../providers/gpuprovider.h"
#include "resourcepage.h"

class QLabel;
class QStackedWidget;
class HistoryGraph;
class Sampler;

// One page per GPU: utilization, a second graph the user picks (memory,
// video engine or power, whichever the card reports; right-click to switch),
// the live readings and the card's description.
//
// A card nothing can read still gets a page, showing what is known about it
// and why the graphs are absent. Silently dropping it would leave a user
// hunting for a GPU the app can plainly see.
class GpuPage : public ResourcePage
{
    Q_OBJECT

public:
    enum class SecondGraph { Memory, Video, Power };

    // `title` matches the sidebar row: "GPU", or "GPU 1" beside other cards.
    GpuPage(Sampler *sampler, const GpuDeviceInfo &device, const QString &title,
            QWidget *parent = nullptr);

    void setSecondGraph(SecondGraph graph);

private:
    bool secondGraphAvailable(SecondGraph graph) const;
    void showSecondGraph(SecondGraph graph);
    void showGraphMenu(const QPoint &position);
    void onGpuSample(const QVector<GpuSnapshot> &snapshots);

    const GpuDeviceInfo m_device;

    HistoryGraph *m_utilizationGraph = nullptr;
    QStackedWidget *m_secondStack = nullptr;
    HistoryGraph *m_memoryGraph = nullptr;
    HistoryGraph *m_videoGraph = nullptr;
    HistoryGraph *m_powerGraph = nullptr;
    SecondGraph m_second = SecondGraph::Memory;
    // Which of the second graphs this card has ever reported a reading for;
    // only those are offered.
    bool m_seenVideo = false;
    bool m_seenPower = false;
    bool m_sampled = false;
    // Bytes per unit on the memory axis. An integrated GPU's carve-out is a
    // few hundred MiB, an unreadable sliver against a GiB axis.
    double m_memoryDivisor = 1073741824.0;

    QLabel *m_utilizationStat = nullptr;
    QLabel *m_videoStat = nullptr;
    QLabel *m_memoryStat = nullptr;
    QLabel *m_temperatureStat = nullptr;
    QLabel *m_powerStat = nullptr;
    QLabel *m_clockStat = nullptr;
    QLabel *m_fanValue = nullptr;
};
