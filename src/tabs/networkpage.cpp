#include "networkpage.h"

#include <QLabel>

#include "../formatting.h"
#include "../sampler.h"
#include "historygraph.h"
#include "resourcecolors.h"

namespace {

// Link speed is reported in Mb/s (decimal megabits), which is how every NIC,
// switch and ISP quotes it — deliberately not converted to the binary units
// the byte counters use.
QString formatLinkSpeed(int megabitsPerSecond)
{
    if (megabitsPerSecond <= 0) {
        return QStringLiteral("—");
    }
    if (megabitsPerSecond >= 1000) {
        return QStringLiteral("%1 Gb/s").arg(megabitsPerSecond / 1000.0, 0, 'g', 3);
    }
    return QStringLiteral("%1 Mb/s").arg(megabitsPerSecond);
}

} // namespace

NetworkPage::NetworkPage(Sampler *sampler, const NetworkDeviceInfo &device,
                         QWidget *parent)
    : ResourcePage(device.kind, resourcecolors::network(), parent)
    , m_device(device)
{
    setDeviceName(m_device.id);

    // Scaling to the link speed would leave ordinary traffic invisible: a
    // browsing session on a 2.5 Gb/s port never leaves the bottom pixel. The
    // axis follows the data instead and its caption says where the top is.
    m_throughputGraph = addGraph(tr("Throughput"));
    m_throughputGraph->setAxisFormat(HistoryGraph::AxisFormat::ByteRate);
    m_throughputGraph->setAutoScale(true, 64.0 * 1024.0);
    m_receiveSeries = m_throughputGraph->addSeries(tr("Receive"));
    m_sendSeries = m_throughputGraph->addSeries(tr("Send"));
    m_throughputGraph->setSeriesDashed(m_sendSeries, true);
    m_throughputGraph->setDecorations(HistoryGraph::Caption | HistoryGraph::Legend);

    m_receiveStat = addStat(tr("Receiving"));
    m_sendStat = addStat(tr("Sending"));

    addDetail(tr("Interface"), m_device.id);
    addDetail(tr("Driver"), m_device.driver);
    addDetail(tr("Bus address"), m_device.busPath);
    // Live values: a cable can be pulled and an address handed back by DHCP
    // without the app restarting.
    m_stateValue = addDetail(tr("State"), QStringLiteral("—"));
    m_speedValue = addDetail(tr("Link speed"), QStringLiteral("—"));
    m_mtuValue = addDetail(tr("MTU"), QStringLiteral("—"));
    m_ipv4Value = addDetail(tr("IPv4"), QStringLiteral("—"), true);
    m_ipv6Value = addDetail(tr("IPv6"), QStringLiteral("—"), true);
    m_macValue = addDetail(tr("MAC"), QStringLiteral("—"));
    m_totalsValue = addDetail(tr("Since boot"), QStringLiteral("—"));
    m_errorsValue = addDetail(tr("Errors / drops"), QStringLiteral("—"));

    connect(sampler, &Sampler::networkSampled, this, &NetworkPage::onNetworkSample);
}

void NetworkPage::onNetworkSample(const QVector<NetworkSnapshot> &snapshots)
{
    for (const NetworkSnapshot &snapshot : snapshots) {
        if (snapshot.id != m_device.id) {
            continue;
        }

        m_throughputGraph->pushValue(m_receiveSeries, snapshot.receiveBytesPerSec);
        m_throughputGraph->pushValue(m_sendSeries, snapshot.sendBytesPerSec);

        m_receiveStat->setText(formatting::byteRate(snapshot.receiveBytesPerSec));
        m_sendStat->setText(formatting::byteRate(snapshot.sendBytesPerSec));

        QString state = snapshot.state.isEmpty()
            ? (snapshot.up ? tr("connected") : tr("not connected"))
            : snapshot.state;
        if (!snapshot.duplex.isEmpty()) {
            state += tr(", %1 duplex").arg(snapshot.duplex);
        }
        m_stateValue->setText(state);
        m_mtuValue->setText(snapshot.mtu > 0 ? QString::number(snapshot.mtu)
                                             : QStringLiteral("—"));

        m_speedValue->setText(formatLinkSpeed(snapshot.linkSpeedMbps));

        // The provider puts IPv4 first, so the split is by content rather than
        // by re-querying: a colon appears in every IPv6 address and in no IPv4
        // one.
        QStringList ipv4;
        QStringList ipv6;
        for (const QString &address : snapshot.addresses) {
            (address.contains(QLatin1Char(':')) ? ipv6 : ipv4).append(address);
        }
        const QString none = QStringLiteral("—");
        // One address per line: an IPv6 address has nowhere to break.
        m_ipv4Value->setText(ipv4.isEmpty() ? none : ipv4.join(QLatin1Char('\n')));
        m_ipv6Value->setText(ipv6.isEmpty() ? none : ipv6.join(QLatin1Char('\n')));
        m_macValue->setText(snapshot.macAddress.isEmpty() ? none
                                                          : snapshot.macAddress);

        m_totalsValue->setText(
            tr("%1 received\n%2 sent")
                .arg(formatting::bytes(snapshot.receiveTotalBytes),
                     formatting::bytes(snapshot.sendTotalBytes)));
        m_errorsValue->setText(
            tr("%1 / %2 in · %3 / %4 out")
                .arg(snapshot.receiveErrors)
                .arg(snapshot.receiveDrops)
                .arg(snapshot.sendErrors)
                .arg(snapshot.sendDrops));
        return;
    }
}
