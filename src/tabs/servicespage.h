#pragma once

#include <QWidget>

#include "searchable.h"

#include "../providers/servicedata.h"
#include "../providers/serviceprovider.h"

class QButtonGroup;
class QLabel;
class QPoint;
class FramedTree;
class PillButton;
class Sampler;
class ServiceFilterProxy;
class ServiceModel;
class ViewHeading;

// Services view: systemd units from the system and user managers, with
// their state, main process and cgroup CPU/memory, a state filter, and
// Start / Stop / Restart / Details. Hidden behind an inline hint where
// systemd does not answer on D-Bus.
class ServicesPage : public QWidget, public Searchable
{
    Q_OBJECT

public:
    explicit ServicesPage(Sampler *sampler, QWidget *parent = nullptr);
    ~ServicesPage() override;

    void setSearchText(const QString &text) override;
    QString searchPlaceholder() const override;

private:
    void onServicesSampled(const ServiceSnapshot &snapshot);
    void updateActions();
    const ServiceInfo *selectedService() const;
    void runAction(ServiceProvider::Action action);
    void showDetails();
    void showRowMenu(const QPoint &pos);
    void restoreColumnState();
    void saveColumnState();

    Sampler *m_sampler;
    ServiceModel *m_model;
    ServiceFilterProxy *m_proxy;
    ViewHeading *m_heading;
    FramedTree *m_tree;
    QLabel *m_hint;
    QButtonGroup *m_filters;
    QWidget *m_filterRow = nullptr;
    PillButton *m_startButton;
    PillButton *m_stopButton;
    PillButton *m_restartButton;
    PillButton *m_detailsButton;
};
