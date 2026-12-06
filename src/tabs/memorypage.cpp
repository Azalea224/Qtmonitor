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

QString gib(quint64 bytes)
{
    return QString::number(bytes / 1073741824.0, 'f', 1);
}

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
            const QString text = QStringLiteral("%1 %2 GiB").arg(part.name, gib(part.bytes));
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

    m_inUseStat->setText(tr("%1 GiB").arg(gib(snapshot.memUsedBytes)));
    m_availableStat->setText(tr("%1 GiB").arg(gib(snapshot.memAvailableBytes)));
    m_committedStat->setText(snapshot.commitLimitBytes > 0
                                 ? tr("%1 / %2 GiB")
                                       .arg(gib(snapshot.committedBytes),
                                            gib(snapshot.commitLimitBytes))
                                 : tr("%1 GiB").arg(gib(snapshot.committedBytes)));
    m_cachedStat->setText(tr("%1 GiB").arg(gib(snapshot.cachedBytes)));
    m_dirtyStat->setText(formatting::bytes(snapshot.dirtyBytes));
    m_swapStat->setText(snapshot.swapTotalBytes > 0
                            ? tr("%1 / %2 GiB")
                                  .arg(gib(snapshot.swapUsedBytes), gib(snapshot.swapTotalBytes))
                            : tr("None"));
}
