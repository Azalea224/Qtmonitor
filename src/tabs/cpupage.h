#pragma once

#include <QVector>

#include "../providers/cpuprovider.h"
#include "resourcepage.h"

class QGridLayout;
class QLabel;
class QStackedWidget;
class HistoryGraph;
class MiniGraph;
class Sampler;

// CPU page: overall utilization, or one small graph per logical processor
// (right-click the graph to switch, as in Mission Center), then speed,
// process and thread counts and the processor's description.
class CpuPage : public ResourcePage
{
    Q_OBJECT

public:
    enum class GraphMode { Overall, LogicalProcessors };

    explicit CpuPage(Sampler *sampler, QWidget *parent = nullptr);

    GraphMode graphMode() const { return m_mode; }
    // Remembered across runs.
    void setGraphMode(GraphMode mode);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QWidget *buildCoreView();
    void buildCoreGrid(int coreCount);
    // Re-chooses the column count for the holder's current size and moves
    // the graphs only when it changes.
    void arrangeCoreGrid();
    void showGraphMenu(const QPoint &position);
    void onCpuSample(const CpuSnapshot &snapshot);

    GraphMode m_mode = GraphMode::Overall;
    QStackedWidget *m_graphStack;
    HistoryGraph *m_overallGraph;
    int m_overallSeries = -1;
    QWidget *m_coreView = nullptr;
    QWidget *m_coreGridHolder = nullptr;
    QGridLayout *m_coreGrid = nullptr;
    int m_coreColumns = 0;
    QVector<MiniGraph *> m_coreGraphs;

    QLabel *m_utilizationStat;
    QLabel *m_speedStat;
    QLabel *m_processesStat;
    QLabel *m_threadsStat;
    QLabel *m_openFilesStat;
    QLabel *m_uptimeStat;
    QLabel *m_logicalValue = nullptr;
    QLabel *m_governorValue = nullptr;  // refreshed every tick
    QLabel *m_powerPrefValue = nullptr; // refreshed every tick
};
