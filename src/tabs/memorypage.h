#pragma once

#include "../providers/memoryprovider.h"
#include "resourcepage.h"

class QLabel;
class HistoryGraph;
class MemoryCompositionBar;
class Sampler;

// Memory page: usage over the last minute, a composition bar splitting RAM
// into in use / dirty / cached / free, then the figures free(1) and
// /proc/meminfo give and the modules' description.
class MemoryPage : public ResourcePage
{
    Q_OBJECT

public:
    explicit MemoryPage(Sampler *sampler, QWidget *parent = nullptr);

private:
    void onMemorySample(const MemorySnapshot &snapshot);

    QString m_moduleType;
    HistoryGraph *m_graph;
    int m_series = -1;
    bool m_axisInitialized = false;
    MemoryCompositionBar *m_composition;

    QLabel *m_inUseStat;
    QLabel *m_availableStat;
    QLabel *m_committedStat;
    QLabel *m_cachedStat;
    QLabel *m_dirtyStat;
    QLabel *m_swapStat;
};
