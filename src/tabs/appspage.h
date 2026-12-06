#pragma once

#include <QWidget>

#include "searchable.h"

#include "../providers/processcontrol.h"
#include "../providers/processprovider.h"

class QPoint;
class FramedTree;
class PillButton;
class ProcessModel;
class ProcessFilterProxy;
class Sampler;
class ViewHeading;

// Apps view, after Mission Center's: "N Running Apps" over the process
// count, Collapse All / Stop / Force Stop / Details, and a framed tree with
// an Apps section (processes grouped by the app they belong to) and a
// Processes section (everything else, grouped by name). Column headers carry
// the column totals.
class AppsPage : public QWidget, public Searchable
{
    Q_OBJECT

public:
    explicit AppsPage(Sampler *sampler, QWidget *parent = nullptr);
    ~AppsPage() override;

    void setSearchText(const QString &text) override;
    QString searchPlaceholder() const override;

private:
    // What Stop, Force Stop and Details act on: the selected process, or an
    // app's main process. pid 0 when nothing signallable is selected.
    struct Target {
        int pid = 0;
        quint64 startTicks = 0;
        QString name;
        QString appId;
        int kind = -1; // ProcessModel::RowKind
    };

    void onProcessesSampled(const ProcessSnapshot &snapshot);
    void updateActions();
    Target selectedTarget() const;
    void showHeaderMenu(const QPoint &pos);
    void showRowMenu(const QPoint &pos);
    void signalSelected(processcontrol::Signal signal);
    void requestKillAfterTerm(int pid, const QString &name);
    // Offers the polkit route for a process this session does not own.
    void escalate(int pid, quint64 startTicks, const QString &name,
                  processcontrol::Signal signal);
    void showDetails();
    void restoreColumnState();
    void saveColumnState();

    Sampler *m_sampler;
    ProcessModel *m_model;
    ProcessFilterProxy *m_proxy;
    ViewHeading *m_heading;
    FramedTree *m_tree;
    PillButton *m_collapseButton;
    PillButton *m_stopButton;
    PillButton *m_forceStopButton;
    PillButton *m_detailsButton;
    ProcessSnapshot m_lastSnapshot; // the inspector's first frame
    // Whether any GPU backend can attribute usage to processes. Decides
    // whether the GPU columns start shown and how the menu labels them.
    bool m_gpuMetricsAvailable = false;

    // Milliseconds a SIGTERM is given to take effect before SIGKILL is offered.
    static constexpr int kTermGraceMsec = 3000;
};
