#include "serviceinspector.h"

#include <QDateTime>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QGridLayout>
#include <QLabel>
#include <QLocale>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QVBoxLayout>

#include "../formatting.h"
#include "../providers/optionaltools.h"
#include "../providers/serviceprovider.h"
#include "../sampler.h"
#include "theming.h"

namespace {

constexpr int kJournalLines = 100;

QLabel *selectableLabel(QWidget *parent)
{
    auto *label = new QLabel(QStringLiteral("—"), parent);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setMinimumWidth(1);
    return label;
}

} // namespace

ServiceInspector::ServiceInspector(Sampler *sampler, const ServiceInfo &service,
                                   QWidget *parent)
    : QDialog(parent)
    , m_service(service)
    , m_title(new QLabel(service.unit, this))
    , m_subtitle(new QLabel(service.description, this))
    , m_journal(new QPlainTextEdit(this))
{
    setWindowTitle(tr("Details — %1").arg(service.unit));
    setModal(true);
    resize(820, 620);

    m_title->setFont(theming::title3Font(font()));
    m_title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    theming::markSecondary(m_subtitle, palette());

    auto *stats = new QGridLayout;
    stats->setHorizontalSpacing(24);
    m_stateValue = addStat(stats, 0, tr("State"));
    m_pidValue = addStat(stats, 1, tr("Main PID"));
    m_cpuValue = addStat(stats, 2, tr("CPU"));
    m_memoryValue = addStat(stats, 3, tr("Memory"));

    auto *details = new QGridLayout;
    details->setHorizontalSpacing(16);
    details->setVerticalSpacing(4);
    details->setColumnStretch(1, 1);
    m_fileValue = addDetail(details, tr("Unit file"));
    m_enabledValue = addDetail(details, tr("Enabled"));
    m_sinceValue = addDetail(details, tr("Active since"));
    m_typeValue = addDetail(details, tr("Type"));
    m_restartsValue = addDetail(details, tr("Restarts"));
    m_cgroupValue = addDetail(details, tr("Control group"));

    auto *journalHeading = new QLabel(tr("Recent log"), this);
    journalHeading->setFont(theming::headingFont(font()));
    m_journal->setReadOnly(true);
    m_journal->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_journal->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    QPushButton *refresh = buttons->addButton(tr("Reload Log"), QDialogButtonBox::ActionRole);
    connect(refresh, &QPushButton::clicked, this, &ServiceInspector::loadJournal);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 18, 18, 12);
    layout->setSpacing(10);
    layout->addWidget(m_title);
    layout->addWidget(m_subtitle);
    layout->addSpacing(4);
    layout->addLayout(stats);
    layout->addSpacing(4);
    layout->addLayout(details);
    layout->addSpacing(4);
    layout->addWidget(journalHeading);
    layout->addWidget(m_journal, 1);
    layout->addWidget(buttons);

    showLive(service);
    loadProperties();
    loadJournal();
    connect(sampler, &Sampler::servicesSampled, this, &ServiceInspector::onServicesSampled);
}

QLabel *ServiceInspector::addStat(QGridLayout *grid, int column, const QString &caption)
{
    auto *captionLabel = new QLabel(caption, this);
    captionLabel->setFont(theming::captionFont(font()));
    theming::markSecondary(captionLabel, palette());
    QLabel *value = selectableLabel(this);
    value->setFont(theming::title3Font(font()));
    grid->addWidget(captionLabel, 0, column);
    grid->addWidget(value, 1, column);
    return value;
}

QLabel *ServiceInspector::addDetail(QGridLayout *grid, const QString &key)
{
    const int row = grid->rowCount();
    auto *keyLabel = new QLabel(key, this);
    theming::markSecondary(keyLabel, palette());
    QLabel *value = selectableLabel(this);
    grid->addWidget(keyLabel, row, 0);
    grid->addWidget(value, row, 1);
    return value;
}

void ServiceInspector::onServicesSampled(const ServiceSnapshot &snapshot)
{
    for (const ServiceInfo &service : snapshot.services) {
        if (service.user == m_service.user && service.unit == m_service.unit) {
            const bool stateChanged = service.activeState != m_service.activeState
                || service.subState != m_service.subState;
            m_service = service;
            showLive(service);
            if (stateChanged) {
                loadProperties(); // "active since", restarts and pid moved on
            }
            return;
        }
    }
    m_stateValue->setText(tr("unloaded"));
}

void ServiceInspector::showLive(const ServiceInfo &service)
{
    m_stateValue->setText(services::describeState(service.activeState, service.subState));
    m_pidValue->setText(service.mainPid > 0 ? QString::number(service.mainPid)
                                            : QStringLiteral("—"));
    m_cpuValue->setText(service.cpuPercent < 0.0
                            ? QStringLiteral("—")
                            : QStringLiteral("%1%").arg(service.cpuPercent, 0, 'f', 1));
    m_memoryValue->setText(service.memoryBytes < 0
                               ? QStringLiteral("—")
                               : formatting::bytes(quint64(service.memoryBytes)));
}

void ServiceInspector::loadProperties()
{
    ServiceProvider::fetchProperties(
        m_service, this, [this](const QVariantMap &unit, const QVariantMap &service) {
            const QString unreadable = tr("— (not readable)");
            const auto text = [&unreadable](const QVariantMap &map, const char *key) {
                const QString value = map.value(QLatin1String(key)).toString();
                return value.isEmpty() ? (map.isEmpty() ? unreadable : QStringLiteral("—"))
                                       : value;
            };
            const QString file = text(unit, "FragmentPath");
            m_fileValue->setText(file);
            m_fileValue->setToolTip(file);
            m_enabledValue->setText(text(unit, "UnitFileState"));
            m_typeValue->setText(text(service, "Type"));
            const QString cgroup = text(service, "ControlGroup");
            m_cgroupValue->setText(cgroup);
            m_cgroupValue->setToolTip(cgroup);

            // Microseconds since the epoch; 0 when the unit is not active.
            const qulonglong since =
                unit.value(QStringLiteral("ActiveEnterTimestamp")).toULongLong();
            m_sinceValue->setText(
                since == 0 ? QStringLiteral("—")
                           : QLocale().toString(
                               QDateTime::fromMSecsSinceEpoch(qint64(since / 1000)),
                               QLocale::ShortFormat));
            const QVariant restarts = service.value(QStringLiteral("NRestarts"));
            m_restartsValue->setText(restarts.isValid() ? restarts.toString()
                                                        : QStringLiteral("—"));
        });
}

void ServiceInspector::loadJournal()
{
    if (!optionaltools::isAvailable(optionaltools::Tool::Journalctl)) {
        m_journal->setPlainText(optionaltools::missingHint(optionaltools::Tool::Journalctl));
        return;
    }
    if (m_journalProcess) {
        return; // one read at a time
    }
    m_journal->setPlainText(tr("Reading the journal…"));

    QStringList arguments;
    if (m_service.user) {
        arguments << QStringLiteral("--user");
    }
    arguments << QStringLiteral("--unit") << m_service.unit << QStringLiteral("--lines")
              << QString::number(kJournalLines) << QStringLiteral("--no-pager")
              << QStringLiteral("--output=short-iso");

    m_journalProcess = new QProcess(this);
    connect(m_journalProcess, &QProcess::finished, this, [this] {
        const QString out = QString::fromUtf8(m_journalProcess->readAllStandardOutput()).trimmed();
        const QString err = QString::fromUtf8(m_journalProcess->readAllStandardError()).trimmed();
        m_journalProcess->deleteLater();
        m_journalProcess = nullptr;

        // journalctl prints "-- No entries --" itself, and its stderr says
        // why the system journal is closed to a user outside the
        // systemd-journal group, which is the reason worth showing.
        QString text = out;
        if (!err.isEmpty()) {
            text = text.isEmpty() ? err : err + QStringLiteral("\n\n") + out;
        }
        if (text.isEmpty()) {
            text = tr("The journal has no entries for this unit.");
        }
        m_journal->setPlainText(text);
        // Newest at the bottom, in view, and scrolled to the start of the line.
        m_journal->moveCursor(QTextCursor::End);
        m_journal->moveCursor(QTextCursor::StartOfLine);
    });
    connect(m_journalProcess, &QProcess::errorOccurred, this,
            [this](QProcess::ProcessError error) {
                if (error != QProcess::FailedToStart || !m_journalProcess) {
                    return;
                }
                m_journal->setPlainText(tr("journalctl could not be started."));
                m_journalProcess->deleteLater();
                m_journalProcess = nullptr;
            });
    m_journalProcess->start(optionaltools::path(optionaltools::Tool::Journalctl), arguments);
}
