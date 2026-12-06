#pragma once

#include "../providers/networkprovider.h"
#include "resourcepage.h"

class QLabel;
class HistoryGraph;
class Sampler;

// One page per network interface: a throughput graph (receive solid, send
// dashed), live rates, link state and the addresses configured right now.
class NetworkPage : public ResourcePage
{
    Q_OBJECT

public:
    NetworkPage(Sampler *sampler, const NetworkDeviceInfo &device,
                QWidget *parent = nullptr);

private:
    void onNetworkSample(const QVector<NetworkSnapshot> &snapshots);

    const NetworkDeviceInfo m_device;

    HistoryGraph *m_throughputGraph = nullptr;
    int m_receiveSeries = -1;
    int m_sendSeries = -1;

    QLabel *m_receiveStat = nullptr;
    QLabel *m_sendStat = nullptr;
    QLabel *m_stateValue = nullptr;
    QLabel *m_speedValue = nullptr;
    QLabel *m_mtuValue = nullptr;
    QLabel *m_ipv4Value = nullptr;
    QLabel *m_ipv6Value = nullptr;
    QLabel *m_macValue = nullptr;
    QLabel *m_totalsValue = nullptr;
    QLabel *m_errorsValue = nullptr;
};
