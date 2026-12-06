#include "mainwindow.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QShortcut>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWindow>

#include "config.h"
#include "headerbar.h"
#include "sampler.h"
#include "settings.h"
#include "settingsdialog.h"
#include "tabs/performancepage.h"
#include "tabs/appspage.h"
#include "tabs/searchable.h"
#include "tabs/servicespage.h"
#include "tabs/startuppage.h"
#include "tabs/userspage.h"

namespace {

const QString kViewKey = QStringLiteral("MainWindow/view");
const QString kSidebarKey = QStringLiteral("MainWindow/sidebarVisible");
const QString kGeometryKey = QStringLiteral("MainWindow/geometry");

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_sampler(new Sampler(this))
    , m_header(new HeaderBar(this))
    , m_searchBar(new QWidget(this))
    , m_searchField(new QLineEdit(m_searchBar))
    , m_stack(new QStackedWidget(this))
{
    setWindowTitle(QStringLiteral("Qtmonitor"));

    m_performancePage = new PerformancePage(m_sampler, this);

    // Scanning every /proc/PID is only worth doing while a view that
    // consumes the process list is on screen; disk and network sampling
    // (which also stats every mounted filesystem) only while Performance is.
    addView(m_performancePage, QStringLiteral("performance"), Glyph::Performance,
            tr("Performance"), tr("CPU, memory, GPU, disks, network and sensors"),
            false, true);
    addView(new AppsPage(m_sampler, this), QStringLiteral("apps"), Glyph::Apps,
            tr("Apps"), tr("Running apps and processes"), true, false);
    addView(new ServicesPage(m_sampler, this), QStringLiteral("services"), Glyph::Services,
            tr("Services"), tr("System and user services"), false, false, true);
    addView(new StartupPage(this), QStringLiteral("startup"), Glyph::Startup,
            tr("Startup"), tr("What starts with your session"), false, false);
    addView(new UsersPage(m_sampler, this), QStringLiteral("users"), Glyph::Users,
            tr("Users"), tr("Resource use per user"), true, false);

    // The search field lives under the header, revealed by the search
    // button or Ctrl+F, and feeds whichever view is showing.
    auto *searchLayout = new QHBoxLayout(m_searchBar);
    searchLayout->setContentsMargins(12, 8, 12, 4);
    searchLayout->addStretch(1);
    searchLayout->addWidget(m_searchField, 3);
    searchLayout->addStretch(1);
    m_searchField->setClearButtonEnabled(true);
    m_searchField->setMaximumWidth(520);
    m_searchField->installEventFilter(this);
    m_searchBar->setVisible(false);
    connect(m_searchField, &QLineEdit::textChanged, this, [this](const QString &text) {
        if (auto *searchable = dynamic_cast<Searchable *>(m_stack->currentWidget())) {
            searchable->setSearchText(text);
        }
    });

    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_header);
    layout->addWidget(m_searchBar);
    layout->addWidget(m_stack, 1);
    setCentralWidget(central);

    connect(m_header, &HeaderBar::viewRequested, this, &MainWindow::showView);
    connect(m_header, &HeaderBar::sidebarToggled, this, [this](bool visible) {
        m_performancePage->setSidebarVisible(visible);
    });
    connect(m_header, &HeaderBar::searchToggled, this, &MainWindow::setSearchVisible);
    connect(m_header, &HeaderBar::preferencesRequested, this, &MainWindow::openSettings);
    connect(m_header, &HeaderBar::shortcutsRequested, this, &MainWindow::showShortcuts);
    connect(m_header, &HeaderBar::aboutRequested, this, &MainWindow::showAbout);

    setupShortcuts();
    qApp->installEventFilter(this);

    m_sampler->setInterval(Settings::instance().pollIntervalMsec());
    connect(&Settings::instance(), &Settings::pollIntervalChanged, m_sampler,
            &Sampler::setInterval);

    restoreSettings();
    m_sampler->start();
}

MainWindow::~MainWindow() = default;

void MainWindow::addView(QWidget *page, const QString &key, Glyph glyph,
                         const QString &text, const QString &toolTip,
                         bool needsProcesses, bool needsResources, bool needsServices)
{
    m_stack->addWidget(page);
    m_header->addView(glyphIcon(glyph), text, toolTip);
    m_views.append({page, key, needsProcesses, needsResources, needsServices});
}

void MainWindow::showView(int index)
{
    if (index < 0 || index >= m_views.size()) {
        return;
    }
    const View &view = m_views.at(index);

    // Search is per view: carrying a filter typed for apps into the startup
    // list would hide rows for no visible reason.
    if (index != m_currentView) {
        setSearchVisible(false);
    }
    m_currentView = index;

    m_stack->setCurrentWidget(view.page);
    m_header->setCurrentView(index);
    m_header->setSidebarButtonVisible(view.page == m_performancePage);
    auto *searchable = dynamic_cast<Searchable *>(view.page);
    m_header->setSearchButtonVisible(searchable != nullptr);
    if (searchable) {
        m_searchField->setPlaceholderText(searchable->searchPlaceholder());
    }

    m_sampler->setProcessSamplingEnabled(view.needsProcesses);
    m_sampler->setResourceSamplingEnabled(view.needsResources);
    m_sampler->setServiceSamplingEnabled(view.needsServices);
}

void MainWindow::setSearchVisible(bool visible)
{
    auto *searchable = dynamic_cast<Searchable *>(m_stack->currentWidget());
    if (visible && !searchable) {
        visible = false;
    }
    if (!visible) {
        // Closing the bar also drops the filter, as in GTK's search bars: a
        // hidden filter is a list that silently lies.
        m_searchField->clear();
    }
    m_searchBar->setVisible(visible);
    m_header->setSearchChecked(visible);
    if (visible) {
        m_searchField->setFocus(Qt::ShortcutFocusReason);
        m_searchField->selectAll();
    }
}

void MainWindow::setPaused(bool paused)
{
    if (paused == m_paused) {
        return;
    }
    m_paused = paused;
    if (paused) {
        m_sampler->stop();
    } else {
        m_sampler->start();
    }
    m_header->setPaused(paused);
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::KeyRelease: {
        auto *key = static_cast<QKeyEvent *>(event);
        if (watched == m_searchField && event->type() == QEvent::KeyPress
            && key->key() == Qt::Key_Escape) {
            setSearchVisible(false);
            return true;
        }
        // Holding Ctrl freezes the graphs, as in Mission Center, so a value
        // can be read before it scrolls away. Only for this window, and the
        // same event reaches every widget on the way, so act once: on the
        // window itself.
        if (key->key() == Qt::Key_Control && !key->isAutoRepeat() && watched == windowHandle()) {
            setPaused(event->type() == QEvent::KeyPress);
        }
        break;
    }
    case QEvent::ApplicationStateChange:
        // A Ctrl released while another window had focus never arrives here,
        // so leaving the window must not leave the graphs frozen.
        if (QGuiApplication::applicationState() != Qt::ApplicationActive) {
            setPaused(false);
        }
        break;
    default:
        break;
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::setupShortcuts()
{
    for (int i = 0; i < m_views.size() && i < 9; ++i) {
        auto *shortcut = new QShortcut(QKeySequence(Qt::ALT | Qt::Key(Qt::Key_1 + i)), this);
        connect(shortcut, &QShortcut::activated, this, [this, i] { showView(i); });
    }

    auto *sidebar = new QShortcut(QKeySequence(Qt::Key_F9), this);
    connect(sidebar, &QShortcut::activated, this, [this] {
        if (m_stack->currentWidget() == m_performancePage) {
            m_header->setSidebarChecked(!m_performancePage->isSidebarVisible());
        }
    });

    auto *search = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_F), this);
    connect(search, &QShortcut::activated, this, [this] { setSearchVisible(true); });

    auto *preferences = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Comma), this);
    connect(preferences, &QShortcut::activated, this, &MainWindow::openSettings);

    auto *shortcuts = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Question), this);
    connect(shortcuts, &QShortcut::activated, this, &MainWindow::showShortcuts);

    auto *quit = new QShortcut(QKeySequence::Quit, this);
    connect(quit, &QShortcut::activated, this, &MainWindow::close);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    saveSettings();
    QMainWindow::closeEvent(event);
}

void MainWindow::openSettings()
{
    if (!m_settingsDialog) {
        m_settingsDialog = new SettingsDialog(this);
    }
    m_settingsDialog->show();
    m_settingsDialog->raise();
    m_settingsDialog->activateWindow();
}

void MainWindow::showShortcuts()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Keyboard Shortcuts"));
    auto *form = new QFormLayout;
    form->setHorizontalSpacing(24);
    const auto add = [form, &dialog](const QString &keys, const QString &action) {
        auto *keyLabel = new QLabel(keys, &dialog);
        QFont bold = keyLabel->font();
        bold.setBold(true);
        keyLabel->setFont(bold);
        form->addRow(keyLabel, new QLabel(action, &dialog));
    };
    add(tr("Alt+1 … Alt+%1").arg(m_views.size()), tr("Switch view"));
    add(tr("F9"), tr("Show or hide the device list"));
    add(tr("Ctrl+F"), tr("Search"));
    add(tr("Escape"), tr("Close search"));
    add(tr("Ctrl (hold)"), tr("Pause refreshing"));
    add(tr("Ctrl+,"), tr("Preferences"));
    add(tr("Ctrl+?"), tr("Keyboard shortcuts"));
    add(tr("Ctrl+Q"), tr("Quit"));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    auto *layout = new QVBoxLayout(&dialog);
    layout->addLayout(form);
    layout->addWidget(buttons);
    dialog.exec();
}

void MainWindow::showAbout()
{
    QMessageBox::about(
        this, tr("About Qtmonitor"),
        tr("<h3>Qtmonitor %1</h3>"
           "<p>A resource and task monitor for Linux, built on Qt.</p>"
           "<p>Licensed under the GNU General Public License, version 3.</p>"
           "<p><a href=\"https://github.com/Azalea224/Qtmonitor\">"
           "github.com/Azalea224/Qtmonitor</a></p>")
            .arg(QCoreApplication::applicationVersion()));
}

void MainWindow::restoreSettings()
{
    QSettings &store = config::store();
    const QByteArray geometry = store.value(kGeometryKey).toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    } else {
        resize(1100, 740);
    }

    const bool sidebar = store.value(kSidebarKey, true).toBool();
    m_performancePage->setSidebarVisible(sidebar);
    m_header->setSidebarChecked(sidebar);

    // Mission Center opens on Performance; after that, wherever the user was.
    const QString key = store.value(kViewKey).toString();
    int index = 0;
    for (int i = 0; i < m_views.size(); ++i) {
        if (m_views.at(i).key == key) {
            index = i;
        }
    }
    showView(index);
}

void MainWindow::saveSettings()
{
    QSettings &store = config::store();
    store.setValue(kGeometryKey, saveGeometry());
    store.setValue(kSidebarKey, m_performancePage->isSidebarVisible());
    if (m_currentView >= 0) {
        store.setValue(kViewKey, m_views.at(m_currentView).key);
    }
}
