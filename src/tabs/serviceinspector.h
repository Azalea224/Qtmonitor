#pragma once

#include <QDialog>

#include "../providers/servicedata.h"

class QGridLayout;
class QLabel;
class QPlainTextEdit;
class QProcess;
class Sampler;

// Details of one service: live state and usage, its unit properties, and
// the last 100 lines of its journal. Keyed by manager and unit name, so it
// follows the unit across ticks and restarts.
class ServiceInspector : public QDialog
{
    Q_OBJECT

public:
    ServiceInspector(Sampler *sampler, const ServiceInfo &service, QWidget *parent = nullptr);

private:
    void onServicesSampled(const ServiceSnapshot &snapshot);
    void showLive(const ServiceInfo &service);
    void loadProperties();
    void loadJournal();
    QLabel *addStat(QGridLayout *grid, int column, const QString &caption);
    QLabel *addDetail(QGridLayout *grid, const QString &key);

    ServiceInfo m_service;

    QLabel *m_title;
    QLabel *m_subtitle;
    QLabel *m_stateValue = nullptr;
    QLabel *m_pidValue = nullptr;
    QLabel *m_cpuValue = nullptr;
    QLabel *m_memoryValue = nullptr;
    QLabel *m_fileValue = nullptr;
    QLabel *m_enabledValue = nullptr;
    QLabel *m_sinceValue = nullptr;
    QLabel *m_typeValue = nullptr;
    QLabel *m_restartsValue = nullptr;
    QLabel *m_cgroupValue = nullptr;
    QPlainTextEdit *m_journal;
    QProcess *m_journalProcess = nullptr;
};
