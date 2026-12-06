#pragma once

#include <QDialog>
#include <QHash>
#include <QPair>
#include <QVector>

#include "../processmodel.h"
#include "../providers/processprovider.h"

class QGridLayout;
class QLabel;
class QPlainTextEdit;
class QTreeWidget;
class QTreeWidgetItem;
class Sampler;

// The application inspector behind the Apps view's Details button: one app
// (or one process and its descendants) in depth — its main process, the
// tree of processes under it, and what the whole thing costs. Live while
// open.
//
// It holds the app id or the pid/start-time pair, never a model index, so it
// follows the app across ticks and notices when it has gone.
class AppInspector : public QDialog
{
    Q_OBJECT

public:
    // With an app id, the subject is that app's processes; without one, the
    // process `pid` (checked against `startTicks`) and its descendants.
    AppInspector(Sampler *sampler, const ProcessSnapshot &snapshot, const QString &appId,
                 int pid, quint64 startTicks, QWidget *parent = nullptr);

private:
    void onProcessesSampled(const ProcessSnapshot &snapshot);
    // The subject's processes in `snapshot`, with the index of the main one
    // in *main (-1 if none is left).
    QVector<ProcessInfo> membersOf(const ProcessSnapshot &snapshot, int *main) const;
    void showMain(const ProcessInfo &main, const ProcessSnapshot &snapshot);
    void showTotals(const QVector<ProcessInfo> &members);
    void showTree(const QVector<ProcessInfo> &members, int mainPid);
    void showEnded();
    QLabel *addStat(QGridLayout *grid, int index, const QString &caption);
    QLabel *addDetail(QGridLayout *grid, const QString &key);

    const QString m_appId;
    const int m_pid;
    const quint64 m_startTicks;
    bool m_ended = false;

    QLabel *m_icon;
    QLabel *m_title;
    QLabel *m_subtitle;
    QHash<int, QLabel *> m_stats; // by ProcessModel::Column, plus kProcesses

    QLabel *m_pidValue = nullptr;
    QLabel *m_parentValue = nullptr;
    QLabel *m_userValue = nullptr;
    QLabel *m_stateValue = nullptr;
    QLabel *m_startedValue = nullptr;
    QLabel *m_exeValue = nullptr;
    QLabel *m_cwdValue = nullptr;
    QLabel *m_oomValue = nullptr;
    QLabel *m_cgroupValue = nullptr;
    QPlainTextEdit *m_command = nullptr;

    QTreeWidget *m_tree;
    QHash<int, QTreeWidgetItem *> m_items;
    // (pid, parent pid) of every row, to tell a value refresh from a change
    // in the tree's shape.
    QVector<QPair<int, int>> m_shape;
};
