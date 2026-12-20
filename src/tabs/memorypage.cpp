#include "memorypage.h"

#include <QEvent>
#include <QCoreApplication>
#include <QHelpEvent>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QVBoxLayout>

#include "../formatting.h"
#include "../providers/hardwareinfo.h"
#include "../sampler.h"
#include "historygraph.h"
#include "resourcecolors.h"
#include "theming.h"

namespace {


} // namespace

// A single rounded bar split into what RAM holds right now, after Mission
// Center's memory composition. The parts come from MemorySnapshot, which
// builds them to add up to MemTotal exactly, so the bar always fills.
class MemoryCompositionBar : public QWidget
{
public:
    explicit MemoryCompositionBar(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setMinimumHeight(kBarHeight + captionHeight() * 2 + 4);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setMouseTracking(true);
    }

    void setSnapshot(const MemorySnapshot &snapshot)
    {
        m_total = snapshot.memTotalBytes;
        m_parts = {
            {QCoreApplication::translate("MemoryPage", "In use"), snapshot.memUsedBytes, 170},
            {QCoreApplication::translate("MemoryPage", "Dirty"),
             snapshot.compositionDirtyBytes, 115},
            // The part of the page cache MemAvailable counts as reclaimable:
            // less than "Cached", which also holds shared memory and tmpfs.
            {QCoreApplication::translate("MemoryPage", "Reclaimable"),
             snapshot.compositionCacheBytes, 55},
            {QCoreApplication::translate("MemoryPage", "Free"), snapshot.compositionFreeBytes, 0},
        };
        update();
    }

    QSize sizeHint() const override { return {400, minimumHeight()}; }

protected:
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::ToolTip) {
            auto *help = static_cast<QHelpEvent *>(event);
            const int index = partAt(help->pos().x());
            if (index >= 0) {
                const Part &part = m_parts.at(index);
                QToolTip::showText(help->globalPos(),
                                   QCoreApplication::translate("MemoryPage", "%1: %2")
                                       .arg(part.name, formatting::bytes(part.bytes)),
                                   this);
            } else {
                QToolTip::hideText();
            }
            return true;
        }
        return QWidget::event(event);
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor base = resourcecolors::memory();
        const QColor dim = theming::secondaryTextColor(palette());
        const QFont caption = theming::captionFont(font());
        painter.setFont(caption);
        const int lineHeight = captionHeight();

        painter.setPen(dim);
        painter.drawText(QRect(0, 0, width(), lineHeight), Qt::AlignLeft | Qt::AlignVCenter,
                         QCoreApplication::translate("MemoryPage", "Memory composition"));

        const QRectF bar = barRect();
        QPainterPath frame;
        frame.addRoundedRect(bar, 7, 7);
        painter.save();
        painter.setClipPath(frame);
        double x = bar.left();
        for (int i = 0; i < m_parts.size(); ++i) {
            const double w = partWidth(i, bar.width());
            if (m_parts.at(i).alpha > 0) {
                QColor fill = base;
                fill.setAlpha(m_parts.at(i).alpha);
                painter.fillRect(QRectF(x, bar.top(), w, bar.height()), fill);
            }
            x += w;
            if (i + 1 < m_parts.size() && w > 0.0) {
                painter.setPen(QPen(base, 1));
                painter.drawLine(QPointF(x, bar.top()), QPointF(x, bar.bottom()));
            }
        }
        painter.restore();
        painter.setPen(QPen(base, 1));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(frame);

        // Legend underneath: swatch and name per part, the sizes on hover.
        const QFontMetrics metrics(caption);
        int lx = 0;
        const int ly = int(bar.bottom()) + 4;
        for (const Part &part : m_parts) {
            const QRectF swatch(lx, ly + (lineHeight - 10) / 2.0, 10, 10);
            QColor fill = base;
            fill.setAlpha(part.alpha);
            painter.setPen(QPen(base, 1));
            painter.setBrush(part.alpha > 0 ? QBrush(fill) : QBrush(Qt::NoBrush));
            painter.drawRoundedRect(swatch.adjusted(0.5, 0.5, -0.5, -0.5), 2, 2);
            painter.setPen(dim);
            const QString text =
                QStringLiteral("%1 %2 GiB").arg(part.name, formatting::gib(part.bytes));
            painter.drawText(QRect(lx + 14, ly, width(), lineHeight),
                             Qt::AlignLeft | Qt::AlignVCenter, text);
            lx += 14 + metrics.horizontalAdvance(text) + 16;
        }
    }

private:
    struct Part {
        QString name;
        quint64 bytes = 0;
        int alpha = 0; // fill strength in the memory colour; 0 is unfilled
    };

    static constexpr int kBarHeight = 34;

    int captionHeight() const
    {
        return QFontMetrics(theming::captionFont(font())).height() + 4;
    }

    QRectF barRect() const
    {
        return QRectF(0.5, captionHeight() + 0.5, width() - 1.0, kBarHeight);
    }

    double partWidth(int index, double total) const
    {
        return m_total > 0 ? total * double(m_parts.at(index).bytes) / double(m_total) : 0.0;
    }

    int partAt(int px) const
    {
        const QRectF bar = barRect();
        double x = bar.left();
        for (int i = 0; i < m_parts.size(); ++i) {
            const double w = partWidth(i, bar.width());
            if (px >= x && px < x + w) {
                return i;
            }
            x += w;
        }
        return -1;
    }

    quint64 m_total = 0;
    QVector<Part> m_parts;
};

MemoryPage::MemoryPage(Sampler *sampler, QWidget *parent)
    : ResourcePage(tr("Memory"), resourcecolors::memory(), parent)
{
    const MemoryStaticInfo info = loadMemoryStaticInfo();
    m_moduleType = info.available ? info.type : QString();

    m_graph = addGraph(tr("Memory usage"));
    m_graph->setYUnit(QStringLiteral("GiB"));
    m_series = m_graph->addSeries(tr("In use"));

    m_composition = new MemoryCompositionBar;
    addGraphWidget(m_composition);

    m_swapGraph = addGraph(tr("Swap usage"));
    m_swapGraph->setYUnit(QStringLiteral("GiB"));
    m_swapSeries = m_swapGraph->addSeries(tr("Used"));
    m_swapGraph->setVisible(false);

    m_inUseStat = addStat(tr("In use"));
    m_availableStat = addStat(tr("Available"));
    m_committedStat = addStat(tr("Committed"));
    m_cachedStat = addStat(tr("Cached"));
    m_dirtyStat = addStat(tr("Dirty"));
    m_swapStat = addStat(tr("Swap used"));

    if (!info.available) {
        addDetail(tr("Modules"),
                  tr("Memory module details unavailable — the udev database has "
                     "no DMI memory properties on this system (needs systemd 255+ "
                     "or a boot-time udev trigger)."),
                  true);
    } else {
        if (info.configuredSpeedMTs > 0) {
            addDetail(tr("Speed"), tr("%1 MT/s").arg(info.configuredSpeedMTs, 0, 'f', 0));
            // Firmware reports the running speed; when the modules' rated
            // speed differs, it is shown too — that usually means XMP/EXPO
            // is set differently from the modules' own profile.
            if (info.ratedSpeedMTs > 0
                && !qFuzzyCompare(info.ratedSpeedMTs, info.configuredSpeedMTs)) {
                addDetail(tr("Rated speed"), tr("%1 MT/s").arg(info.ratedSpeedMTs, 0, 'f', 0));
            }
        }
        addDetail(tr("Type"), info.type);
        addDetail(tr("Configuration"),
                  tr("%1 × %2").arg(info.stickCount).arg(formatting::bytes(info.perStickBytes)));
        addDetail(tr("Manufacturer"), info.manufacturer);
        addDetail(tr("Part number"), info.partNumber);
        if (info.ranks > 0) {
            addDetail(tr("Ranks"), QString::number(info.ranks));
        }
    }

    connect(sampler, &Sampler::memorySampled, this, &MemoryPage::onMemorySample);
}

void MemoryPage::onMemorySample(const MemorySnapshot &snapshot)
{
    if (!m_axisInitialized && snapshot.memTotalBytes > 0) {
        m_graph->setYMax(snapshot.memTotalBytes / 1073741824.0);
        setDeviceName(m_moduleType.isEmpty()
                          ? formatting::bytes(snapshot.memTotalBytes)
                          : tr("%1 %2").arg(formatting::bytes(snapshot.memTotalBytes),
                                            m_moduleType));
        m_axisInitialized = true;
    }
    m_graph->pushValue(m_series, snapshot.memUsedBytes / 1073741824.0);
    m_composition->setSnapshot(snapshot);

    m_inUseStat->setText(tr("%1 GiB").arg(formatting::gib(snapshot.memUsedBytes)));
    m_availableStat->setText(tr("%1 GiB").arg(formatting::gib(snapshot.memAvailableBytes)));
    m_committedStat->setText(snapshot.commitLimitBytes > 0
                                 ? tr("%1 / %2 GiB")
                                       .arg(formatting::gib(snapshot.committedBytes),
                                            formatting::gib(snapshot.commitLimitBytes))
                                 : tr("%1 GiB").arg(formatting::gib(snapshot.committedBytes)));
    m_cachedStat->setText(tr("%1 GiB").arg(formatting::gib(snapshot.cachedBytes)));
    m_dirtyStat->setText(formatting::bytes(snapshot.dirtyBytes));
    updateSwap(snapshot);

    m_swapStat->setText(snapshot.swapTotalBytes > 0
                            ? tr("%1 / %2 GiB")
                                  .arg(formatting::gib(snapshot.swapUsedBytes),
                                       formatting::gib(snapshot.swapTotalBytes))
                            : tr("None"));
}

void MemoryPage::updateSwap(const MemorySnapshot &snapshot)
{
    m_swapGraph->setVisible(snapshot.swapTotalBytes > 0);
    if (snapshot.swapTotalBytes == 0) {
        return;
    }
    // Swap can be added or removed at runtime (swapon), so the axis follows.
    if (snapshot.swapTotalBytes != m_swapAxisBytes) {
        m_swapGraph->setYMax(snapshot.swapTotalBytes / 1073741824.0);
        m_swapAxisBytes = snapshot.swapTotalBytes;
    }
    m_swapGraph->pushValue(m_swapSeries, snapshot.swapUsedBytes / 1073741824.0);

    if (!snapshot.zram.isEmpty() && m_zramSeries < 0) {
        m_zramSeries = m_swapGraph->addSeries(tr("Compressed in RAM"));
        m_swapGraph->setSeriesDashed(m_zramSeries, true);
    }
    if (m_zramSeries >= 0) {
        qint64 inRam = 0;
        for (const ZramDevice &device : snapshot.zram) {
            inRam += qMax<qint64>(0, device.memoryUsedBytes);
        }
        m_swapGraph->pushValue(m_zramSeries, inRam / 1073741824.0);
    }

    for (const ZramDevice &device : snapshot.zram) {
        auto it = m_zramLabels.find(device.name);
        if (it == m_zramLabels.end()) {
            addDetailHeading(tr("Compressed swap (%1)").arg(device.name));
            ZramLabels labels;
            labels.size = addDetail(tr("Size"), QStringLiteral("—"));
            if (!device.algorithm.isEmpty()) {
                addDetail(tr("Algorithm"), device.algorithm);
            }
            labels.stored = addDetail(tr("Stored"), QStringLiteral("—"));
            labels.compressed = addDetail(tr("In RAM"), QStringLiteral("—"));
            labels.ratio = addDetail(tr("Compression ratio"), QStringLiteral("—"));
            it = m_zramLabels.insert(device.name, labels);
        }
        const ZramLabels &labels = it.value();
        labels.size->setText(formatting::bytes(device.diskSizeBytes));
        labels.stored->setText(device.originalBytes < 0
                                   ? QStringLiteral("—")
                                   : formatting::bytes(quint64(device.originalBytes)));
        labels.compressed->setText(device.memoryUsedBytes < 0
                                       ? QStringLiteral("—")
                                       : formatting::bytes(quint64(device.memoryUsedBytes)));
        // Stored over compressed, as zramctl's DATA / COMPR: what the
        // compressor achieves. Allocator overhead is left to "In RAM", since
        // on a near-empty device it dwarfs the data and reads as "0.2×".
        labels.ratio->setText(device.originalBytes > 0 && device.compressedBytes > 0
                                  ? tr("%1×").arg(double(device.originalBytes)
                                                      / double(device.compressedBytes),
                                                  0, 'f', 1)
                                  : QStringLiteral("—"));
    }
}
