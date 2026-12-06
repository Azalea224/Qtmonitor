#include "servicespage.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QVBoxLayout>

#include "../config.h"
#include "../headerbar.h"
#include "../sampler.h"
#include "../servicemodel.h"
#include "framedtree.h"
#include "serviceinspector.h"
#include "theming.h"
#include "viewheading.h"

namespace {

const QString kHeaderStateKey = QStringLiteral("Services/headerState");

QString busName(const ServiceInfo &service)
{
    return service.user ? QCoreApplication::translate("ServicesPage", "user service")
                        : QCoreApplication::translate("ServicesPage", "system service");
}

} // namespace

ServicesPage::ServicesPage(Sampler *sampler, QWidget *parent)
    : QWidget(parent)
    , m_sampler(sampler)
    , m_model(new ServiceModel(this))
    , m_proxy(new ServiceFilterProxy(this))
    , m_heading(new ViewHeading(this))
    , m_tree(new FramedTree(ServiceModel::TotalRole, this))
    , m_hint(new QLabel(this))
    , m_filters(new QButtonGroup(this))
{
    m_proxy->setSourceModel(m_model);

    // State filter: a segmented row of pills, as in the header's switcher.
    auto *filterRow = new QWidget(m_heading);
    auto *filterLayout = new QHBoxLayout(filterRow);
    filterLayout->setContentsMargins(0, 0, 12, 0);
    filterLayout->setSpacing(2);
    const QList<QPair<QString, int>> filters = {
        {tr("All"), -1},
        {tr("Running"), int(services::Category::Running)},
        {tr("Failed"), int(services::Category::Failed)},
        {tr("Stopped"), int(services::Category::Stopped)},
    };
    for (const auto &[text, category] : filters) {
        auto *button = new PillButton(QIcon(), text, filterRow);
        button->setCheckable(true);
        button->setFocusPolicy(Qt::StrongFocus);
        // Ids are the category + 1: QButtonGroup takes -1 to mean "pick an
        // id for me", so "all" cannot be -1 here.
        m_filters->addButton(button, category + 1);
        filterLayout->addWidget(button);
    }
    m_filters->setExclusive(true);
    m_filters->button(0)->setChecked(true);
    m_filters->button(int(services::Category::Stopped) + 1)
        ->setToolTip(tr("Inactive units, and oneshot units that ran and exited"));
    m_heading->addWidget(filterRow);
    m_filterRow = filterRow;

    m_startButton = m_heading->addButton(tr("Start"), tr("Start the selected service"));
    m_stopButton = m_heading->addButton(tr("Stop"), tr("Stop the selected service"));
    m_restartButton = m_heading->addButton(tr("Restart"), tr("Restart the selected service"));
    m_detailsButton = m_heading->addButton(
        tr("Details"), tr("Show the selected service's properties and recent log"));
    m_heading->setTitle(tr("Services"));

    m_hint->setWordWrap(true);
    m_hint->setAlignment(Qt::AlignCenter);
    m_hint->setVisible(false);
    theming::markSecondary(m_hint, palette());

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 12, 16, 16);
    layout->setSpacing(12);
    layout->addWidget(m_heading);
    layout->addWidget(m_tree, 1);
    layout->addWidget(m_hint, 1);

    FramedTreeView *view = m_tree->view();
    m_tree->delegate()->setSectionRows(true);
    view->setModel(m_proxy);
    view->setSectionRows(true);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setSortingEnabled(true);
    view->sortByColumn(ServiceModel::Name, Qt::AscendingOrder);
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    QHeaderView *header = view->header();
    header->setSectionsMovable(true);
    header->setStretchLastSection(false);
    header->setSectionResizeMode(QHeaderView::Interactive);

    const auto reopen = [view] { view->expandSections(); };
    connect(m_proxy, &QAbstractItemModel::rowsInserted, view, reopen, Qt::QueuedConnection);
    connect(m_proxy, &QAbstractItemModel::layoutChanged, view, reopen, Qt::QueuedConnection);
    connect(m_proxy, &QAbstractItemModel::modelReset, view, reopen, Qt::QueuedConnection);

    connect(m_filters, &QButtonGroup::idClicked, this, [this, view](int id) {
        m_proxy->setCategory(id - 1);
        view->expandSections();
    });
    connect(m_startButton, &PillButton::clicked, this,
            [this] { runAction(ServiceProvider::Action::Start); });
    connect(m_stopButton, &PillButton::clicked, this,
            [this] { runAction(ServiceProvider::Action::Stop); });
    connect(m_restartButton, &PillButton::clicked, this,
            [this] { runAction(ServiceProvider::Action::Restart); });
    connect(m_detailsButton, &PillButton::clicked, this, &ServicesPage::showDetails);
    connect(view, &QWidget::customContextMenuRequested, this, &ServicesPage::showRowMenu);
    connect(view, &QAbstractItemView::doubleClicked, this, [this] {
        if (selectedService()) {
            showDetails();
        }
    });
    connect(view->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            &ServicesPage::updateActions);
    connect(sampler, &Sampler::servicesSampled, this, &ServicesPage::onServicesSampled);

    restoreColumnState();
    // The description takes the leftover width; it is the column most
    // worth reading in full.
    header->setSectionResizeMode(ServiceModel::Description, QHeaderView::Stretch);
    updateActions();
}

ServicesPage::~ServicesPage()
{
    saveColumnState();
}

void ServicesPage::restoreColumnState()
{
    FramedTreeView *view = m_tree->view();
    const QByteArray state = config::store().value(kHeaderStateKey).toByteArray();
    if (!state.isEmpty() && view->header()->restoreState(state)
        && view->header()->count() == ServiceModel::ColumnCount) {
        return;
    }
    const int widths[] = {280, 300, 150, 90, 90, 110};
    for (int column = 0; column < ServiceModel::ColumnCount; ++column) {
        view->setColumnWidth(column, qMax(widths[column], view->header()->sectionSizeHint(column)));
    }
}

void ServicesPage::saveColumnState()
{
    config::store().setValue(kHeaderStateKey, m_tree->view()->header()->saveState());
}

void ServicesPage::onServicesSampled(const ServiceSnapshot &snapshot)
{
    // Without either manager there is nothing to list: say why instead.
    const bool noSystemd = snapshot.listed && !snapshot.systemAvailable
        && !snapshot.userAvailable;
    m_tree->setVisible(!noSystemd);
    m_hint->setVisible(noSystemd);
    m_filterRow->setVisible(!noSystemd);
    if (noSystemd) {
        m_hint->setText(tr("Services need systemd, which did not answer on D-Bus. "
                           "This system may use another init, or run without a "
                           "system bus."));
        m_heading->setTitle(tr("Services"));
        m_heading->setSubtitle(QString());
        return;
    }

    m_model->setSnapshot(snapshot);
    if (!snapshot.listed) {
        m_heading->setSubtitle(tr("Loading…"));
        return;
    }
    m_heading->setTitle(tr("%n Running Service(s)", "", m_model->runningCount()));
    QString subtitle = tr("%n Service(s) Loaded", "", m_model->serviceCount());
    if (!snapshot.userAvailable) {
        subtitle += QStringLiteral("  ·  ") + tr("user services unavailable");
    } else if (!snapshot.systemAvailable) {
        subtitle += QStringLiteral("  ·  ") + tr("system services unavailable");
    }
    m_heading->setSubtitle(subtitle);
    m_tree->view()->expandSections();
    updateActions();
}

const ServiceInfo *ServicesPage::selectedService() const
{
    const QModelIndex index = m_tree->view()->currentIndex();
    if (!index.isValid()) {
        return nullptr;
    }
    return m_model->serviceAt(m_proxy->mapToSource(index));
}

void ServicesPage::updateActions()
{
    const ServiceInfo *service = selectedService();
    const bool running = service
        && services::categoryOf(service->activeState, service->subState)
            == services::Category::Running;
    // A oneshot that exited can be started again; a running unit only
    // stopped or restarted.
    m_startButton->setEnabled(service && !running);
    m_stopButton->setEnabled(running
                             || (service && service->activeState == QLatin1String("active")));
    m_restartButton->setEnabled(service != nullptr);
    m_detailsButton->setEnabled(service != nullptr);
}

void ServicesPage::runAction(ServiceProvider::Action action)
{
    const ServiceInfo *selected = selectedService();
    if (!selected) {
        return;
    }
    const ServiceInfo service = *selected; // the model moves on under the dialog

    QString title;
    switch (action) {
    case ServiceProvider::Action::Start:
        title = tr("Start");
        break;
    case ServiceProvider::Action::Stop:
        title = tr("Stop");
        if (QMessageBox::question(this, title,
                                  tr("Stop %1 (%2)?\n\nWhatever depends on it may stop "
                                     "working until it is started again.")
                                      .arg(service.unit, busName(service)),
                                  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
            != QMessageBox::Yes) {
            return;
        }
        break;
    case ServiceProvider::Action::Restart:
        title = tr("Restart");
        if (QMessageBox::question(this, title,
                                  tr("Restart %1 (%2)?").arg(service.unit, busName(service)),
                                  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
            != QMessageBox::Yes) {
            return;
        }
        break;
    }

    // Polkit asks for authorization itself where a system unit needs it.
    ServiceProvider::control(service, action, this,
                             [this, title, unit = service.unit](const QString &error) {
                                 if (error.isEmpty()) {
                                     return; // the next tick shows the new state
                                 }
                                 QMessageBox::warning(this, title,
                                                      tr("%1: %2").arg(unit, error));
                             });
}

void ServicesPage::showDetails()
{
    const ServiceInfo *service = selectedService();
    if (!service) {
        return;
    }
    ServiceInspector inspector(m_sampler, *service, this);
    inspector.exec();
}

void ServicesPage::showRowMenu(const QPoint &pos)
{
    if (!selectedService()) {
        return;
    }
    QMenu menu(this);
    QAction *start = menu.addAction(tr("Start"));
    start->setEnabled(m_startButton->isEnabled());
    QAction *stop = menu.addAction(tr("Stop"));
    stop->setEnabled(m_stopButton->isEnabled());
    QAction *restart = menu.addAction(tr("Restart"));
    menu.addSeparator();
    QAction *details = menu.addAction(tr("Details"));

    const QAction *chosen = menu.exec(m_tree->view()->viewport()->mapToGlobal(pos));
    if (chosen == start) {
        runAction(ServiceProvider::Action::Start);
    } else if (chosen == stop) {
        runAction(ServiceProvider::Action::Stop);
    } else if (chosen == restart) {
        runAction(ServiceProvider::Action::Restart);
    } else if (chosen == details) {
        showDetails();
    }
}

void ServicesPage::setSearchText(const QString &text)
{
    m_proxy->setSearchText(text);
    m_tree->view()->expandSections();
}

QString ServicesPage::searchPlaceholder() const
{
    return tr("Search by name or description");
}
