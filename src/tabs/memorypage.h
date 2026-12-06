#pragma once

#include <QHash>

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
    void updateSwap(const MemorySnapshot &snapshot);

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

    // Swap over the last minute; when zram backs it, a dashed second series
    // for the RAM the compressed data really takes. Hidden with no swap.
    HistoryGraph *m_swapGraph;
    int m_swapSeries = -1;
    int m_zramSeries = -1;
    quint64 m_swapAxisBytes = 0;

    // One block of details per zram device, built on the first sample that
    // lists it (the devices are only known from a sample).
    struct ZramLabels {
        QLabel *size = nullptr;
        QLabel *stored = nullptr;
        QLabel *compressed = nullptr;
        QLabel *ratio = nullptr;
    };
    QHash<QString, ZramLabels> m_zramLabels;
};
