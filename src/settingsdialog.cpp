#include "settingsdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFormLayout>
#include <QLabel>
#include <QStandardItemModel>
#include <QStyleFactory>
#include <QTimer>
#include <QVBoxLayout>

#include "hosttheme.h"
#include "settings.h"
#include "tabs/theming.h"

SettingsDialog::SettingsDialog(QWidget *parent)
    : QDialog(parent)
    , m_interval(new QComboBox(this))
    , m_temperature(new QComboBox(this))
    , m_theme(new QComboBox(this))
    , m_themeNote(new QLabel(this))
    , m_kernelThreads(new QCheckBox(tr("Show kernel threads in the process list"),
                                    this))
    , m_note(new QLabel(tr("Graphs keep a 60-second window at every update "
                           "speed."),
                        this))
{
    setWindowTitle(tr("Qtmonitor Settings"));

    Settings &settings = Settings::instance();

    auto *layout = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    layout->addLayout(form);

    const QVector<int> intervals = Settings::pollIntervalChoices();
    for (const int msec : intervals) {
        m_interval->addItem(Settings::describePollInterval(msec), msec);
    }
    // A value restored from a hand-edited config need not be one of the
    // offered speeds, so it is added rather than silently snapped to one.
    if (m_interval->findData(settings.pollIntervalMsec()) < 0) {
        m_interval->addItem(Settings::describePollInterval(settings.pollIntervalMsec()),
                            settings.pollIntervalMsec());
    }
    m_interval->setCurrentIndex(m_interval->findData(settings.pollIntervalMsec()));
    form->addRow(tr("Update speed:"), m_interval);

    m_temperature->addItem(tr("Celsius (°C)"),
                           int(Settings::TemperatureUnit::Celsius));
    m_temperature->addItem(tr("Fahrenheit (°F)"),
                           int(Settings::TemperatureUnit::Fahrenheit));
    m_temperature->setCurrentIndex(m_temperature->findData(int(settings.temperatureUnit())));
    form->addRow(tr("Temperature:"), m_temperature);

    m_theme->addItem(tr("Follow the desktop"), int(Settings::Theme::System));
    m_theme->addItem(tr("Light"), int(Settings::Theme::Light));
    m_theme->addItem(tr("Dark"), int(Settings::Theme::Dark));
    if (hosttheme::inAppImage()) {
        // The AppImage cannot load the desktop's Qt theme plugin, so it
        // offers to read that tool's settings itself. Anywhere else the
        // plugin loads and "Follow the desktop" already is this.
        const hosttheme::Environment environment = hosttheme::Environment::current();
        for (const hosttheme::Source source :
             {hosttheme::Source::Qt5ct, hosttheme::Source::Qt6ct, hosttheme::Source::QtEngine}) {
            const bool found = !hosttheme::configFile(source, environment).isEmpty();
            m_theme->addItem(found ? tr("Use %1 settings").arg(hosttheme::key(source))
                                   : tr("Use %1 settings (none found)").arg(hosttheme::key(source)),
                             int(Settings::themeOf(source)));
            if (!found) {
                // Listed, so that it is clear the tool is known, but there
                // is nothing to choose.
                if (auto *model = qobject_cast<QStandardItemModel *>(m_theme->model())) {
                    model->item(m_theme->count() - 1)->setEnabled(false);
                }
            }
        }
    }
    m_theme->setCurrentIndex(m_theme->findData(int(settings.effectiveTheme())));
    form->addRow(tr("Appearance:"), m_theme);

    m_themeNote->setWordWrap(true);
    theming::markSecondary(m_themeNote, palette());
    form->addRow(QString(), m_themeNote);
    updateThemeNote();

    m_kernelThreads->setChecked(settings.showKernelThreads());
    form->addRow(QString(), m_kernelThreads);

    theming::markSecondary(m_note, palette());
    layout->addWidget(m_note);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);

    connect(m_interval, &QComboBox::currentIndexChanged, this, [this, &settings] {
        settings.setPollIntervalMsec(m_interval->currentData().toInt());
    });
    connect(m_temperature, &QComboBox::currentIndexChanged, this, [this, &settings] {
        settings.setTemperatureUnit(
            static_cast<Settings::TemperatureUnit>(m_temperature->currentData().toInt()));
    });
    connect(m_theme, &QComboBox::currentIndexChanged, this, [this, &settings] {
        settings.setTheme(static_cast<Settings::Theme>(m_theme->currentData().toInt()));
    });
    connect(&settings, &Settings::themeChanged, this, &SettingsDialog::updateThemeNote);
    connect(m_kernelThreads, &QCheckBox::toggled, &settings,
            &Settings::setShowKernelThreads);

    // The Processes tab has its own checkbox for the same setting, so follow
    // it while this dialog is open.
    connect(&settings, &Settings::showKernelThreadsChanged, m_kernelThreads,
            &QCheckBox::setChecked);
}

void SettingsDialog::updateThemeNote()
{
    const Settings &settings = Settings::instance();
    const std::optional<hosttheme::Source> source =
        Settings::hostSource(settings.effectiveTheme());
    m_themeNote->setVisible(source.has_value());
    if (isVisible()) {
        // A dialog grows by itself for a note that appears or gets longer,
        // but keeps the room of one that went. Once the layout has the new
        // text, take the size that fits it.
        QTimer::singleShot(0, this, &QWidget::adjustSize);
    }
    if (!source) {
        return;
    }
    const QString tool = hosttheme::key(*source);
    const std::optional<hosttheme::Theme> &theme = settings.hostTheme();
    if (!theme) {
        m_themeNote->setText(
            tr("%1 has no settings to read, so the desktop's appearance is used.").arg(tool));
        return;
    }

    QStringList sentences;
    sentences << (theme->palette
                      ? tr("Colors, fonts and icons are read from %1's settings.").arg(tool)
                      : tr("Fonts and icons are read from %1's settings. It sets no color "
                           "scheme, so the colors are the desktop's.")
                            .arg(tool));
    // The widget style is the one thing that cannot be read from a file.
    if (!theme->style.isEmpty()
        && !QStyleFactory::keys().contains(theme->style, Qt::CaseInsensitive)) {
        sentences << tr("Its widget style, %1, is a plugin of the system's Qt and cannot be "
                        "loaded into the AppImage.")
                         .arg(theme->style);
    }
    sentences << tr("Changes made in %1 are picked up when Qtmonitor starts.").arg(tool);
    m_themeNote->setText(sentences.join(QLatin1Char(' ')));
}

void SettingsDialog::changeEvent(QEvent *event)
{
    // Switching the appearance from this very dialog repaints it, so the
    // dimmed notes have to be re-derived from the new palette.
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::ApplicationPaletteChange) {
        theming::markSecondary(m_note, palette());
        theming::markSecondary(m_themeNote, palette());
    }
    QDialog::changeEvent(event);
}
