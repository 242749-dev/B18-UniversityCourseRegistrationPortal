#include "registration_window.h"

#include "clash_tab.h"
#include "dashboard_style.h"
#include "portal_tab.h"
#include "registration_surge.h"
#include "seat_tab.h"

#include <QCloseEvent>
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTimer>

#include <algorithm>

namespace b18::app {

namespace {

QIcon moduleIcon(int module)
{
    QPixmap image(22, 22);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#BFD2EE"), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (module == 0) {
        painter.drawEllipse(QRectF(8, 3, 6, 6));
        painter.drawRoundedRect(QRectF(4.5, 12, 13, 6), 3, 3);
    } else if (module == 1) {
        for (int x : {4, 12}) {
            for (int y : {4, 12}) {
                painter.drawRoundedRect(QRectF(x, y, 6, 6), 1.2, 1.2);
            }
        }
    } else if (module == 2) {
        painter.drawRoundedRect(QRectF(3.5, 5, 15, 13), 2, 2);
        painter.drawLine(QPointF(4, 9), QPointF(18, 9));
        painter.drawLine(QPointF(8, 3), QPointF(8, 7));
        painter.drawLine(QPointF(14, 3), QPointF(14, 7));
        painter.drawLine(QPointF(8, 13), QPointF(14, 13));
    } else {
        painter.drawPolyline(QPolygonF({{3, 14}, {7, 14}, {10, 6}, {13, 17}, {16, 11}, {19, 11}}));
    }
    return QIcon(image);
}

} // namespace

RegistrationWindow::RegistrationWindow()
{
    ui::applyTheme();
    setWindowTitle(QStringLiteral("B18 University Course Registration Portal"));
    resize(1280, 800);
    setMinimumSize(820, 590);

    auto* shell = new QWidget(this);
    auto* shellLayout = new QHBoxLayout(shell);
    shellLayout->setContentsMargins(0, 0, 0, 0);
    shellLayout->setSpacing(0);
    auto* navigation = new QWidget(shell);
    navigation->setObjectName(QStringLiteral("navigation"));
    navigation->setFixedWidth(194);
    auto* navLayout = new QVBoxLayout(navigation);
    navLayout->setContentsMargins(12, 22, 12, 14);
    navLayout->setSpacing(6);

    auto* brand = new QHBoxLayout;
    brand->setSpacing(9);
    auto* monogram = ui::text(QStringLiteral("B18"), "monogram", navigation);
    monogram->setFixedSize(37, 38);
    monogram->setAlignment(Qt::AlignCenter);
    brand->addWidget(monogram);
    auto* wordmark = new QVBoxLayout;
    wordmark->setSpacing(2);
    wordmark->addWidget(ui::text(tr("B18 University"), "brand", navigation));
    wordmark->addWidget(ui::text(tr("Course registration"), "brandDetail", navigation));
    brand->addLayout(wordmark, 1);
    navLayout->addLayout(brand);
    navLayout->addSpacing(22);
    shellLayout->addWidget(navigation);

    auto* workspace = new QWidget(shell);
    workspace->setObjectName(QStringLiteral("workspace"));
    auto* workspaceLayout = new QVBoxLayout(workspace);
    workspaceLayout->setContentsMargins(0, 0, 0, 0);
    workspaceLayout->setSpacing(0);
    auto* header = new QWidget(workspace);
    header->setObjectName(QStringLiteral("workspaceHeader"));
    auto* headerRow = new QHBoxLayout(header);
    headerRow->setContentsMargins(23, 14, 23, 13);
    auto* headings = new QVBoxLayout;
    headings->setSpacing(3);
    auto* title = ui::text({}, "title", header);
    auto* description = ui::text({}, "muted", header);
    headings->addWidget(title);
    headings->addWidget(description);
    headerRow->addLayout(headings, 1);
    auto* health = new QLabel(header);
    headerRow->addWidget(health, 0, Qt::AlignVCenter);
    workspaceLayout->addWidget(header);

    auto* pages = new QStackedWidget(workspace);
    pages->setObjectName(QStringLiteral("modulePages"));
    auto* navGroup = new QButtonGroup(this);
    const std::array<QString, 4> titles{tr("Student Portal"), tr("Seat Allocator"),
                                       tr("Timetable Clash Checker"), tr("Registration Surge")};
    const std::array<QString, 4> subtitles{tr("Submit course requests and manage your registrations."),
        tr("Track capacity, allocation outcomes and course waitlists."),
        tr("Review course schedules, timetable conflicts and cache performance."),
        tr("Run registration workloads and monitor the worker processes.")};
    portal_ = new portal::PortalTab(pages, &workers_);
    seat_ = new seat::SeatTab(portal_->fifoDirectory(), pages, &workers_);
    clash_ = new clash::ClashTab(portal_->fifoDirectory(), pages, &workers_);
    surge_ = new RegistrationSurge(*portal_, *seat_, *clash_, workers_, pages);
    const std::array<QWidget*, 4> modules{portal_, seat_, clash_, surge_};
    for (int index = 0; index < static_cast<int>(modules.size()); ++index) {
        auto* scroll = new QScrollArea(pages);
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scroll->setWidget(modules[index]);
        pages->addWidget(scroll);
        auto* nav = new QPushButton(index == 2 ? tr("Timetable Checker") : titles[index], navigation);
        nav->setObjectName(QStringLiteral("moduleNav%1").arg(index));
        nav->setAccessibleName(titles[index]);
        nav->setIcon(moduleIcon(index));
        nav->setIconSize(QSize(19, 19));
        nav->setCheckable(true);
        ui::button(nav, "nav");
        navGroup->addButton(nav, index);
        navLayout->addWidget(nav);
        connect(nav, &QPushButton::clicked, pages, [pages, index] { pages->setCurrentIndex(index); });
    }
    navLayout->addStretch();
    const auto updatePage = [title, description, titles, subtitles](int index) {
        title->setText(titles[index]);
        description->setText(subtitles[index]);
    };
    connect(pages, &QStackedWidget::currentChanged, this, updatePage);
    navGroup->button(0)->setChecked(true);
    updatePage(0);
    const auto updateHealth = [this, health] {
        const auto& members = workers_.members();
        const int running = std::count_if(members.begin(), members.end(), [](const auto& member) {
            return member.state == WorkerState::Running;
        });
        health->setText(workers_.paused() ? tr("Workers paused") : tr("%1 / 3 workers running").arg(running));
        ui::badge(health, running == 3 && !workers_.paused() ? ui::Tone::Success : ui::Tone::Warning);
    };
    connect(&workers_, &WorkerGroup::changed, this, updateHealth);
    updateHealth();
    workspaceLayout->addWidget(pages, 1);
    shellLayout->addWidget(workspace, 1);
    setCentralWidget(shell);

    portal_->setRemovalHandler([this](const ipc::Frame& frame) { return seat_->removeRegistration(frame); });
    connect(portal_, &portal::PortalTab::timetableFeedback, clash_, &clash::ClashTab::settle);
    connect(seat_, &seat::SeatTab::waitlistPositionChanged, portal_, &portal::PortalTab::updateWaitlistPosition);
    connect(portal_, &portal::PortalTab::registrationSubmitted, clash_, &clash::ClashTab::validationSubmitted);
    connect(portal_, &portal::PortalTab::registrationFinished, clash_, [this](qulonglong id, bool interrupted) {
        if (interrupted) {
            clash_->validationInterrupted(id);
        }
    });
    connect(seat_, &seat::SeatTab::workerStopped, portal_, &portal::PortalTab::registrationUnavailable);
    connect(clash_, &clash::ClashTab::workerStopped, portal_, &portal::PortalTab::registrationUnavailable);
    connect(portal_, &portal::PortalTab::registrationFinished, this, [this] { finishClosing(); });
    connect(portal_, &portal::PortalTab::removalFinished, this, [this] { finishClosing(); });
    if (!seat_->workerRunning() || !clash_->workerRunning()) {
        portal_->registrationUnavailable();
    }
}

RegistrationWindow::~RegistrationWindow()
{
    workers_.resumeForShutdown();
    // Stop the FIFO peers before their owner deletes the directory. Keep
    // the group alive until every WorkerProcess has reaped its child.
    delete surge_;
    delete clash_;
    delete seat_;
    delete portal_;
}

void RegistrationWindow::closeEvent(QCloseEvent* event)
{
    if (drained_) {
        event->accept();
        return;
    }
    event->ignore();
    if (!closing_) {
        closing_ = true;
        surge_->finishSubmitting();
        portal_->finishSubmitting();
        workers_.resumeForShutdown();
        finishClosing();
    }
}

void RegistrationWindow::finishClosing()
{
    if (closing_ && !drained_ && portal_->pendingRegistrations() == 0 && !portal_->hasPendingRemovals()) {
        drained_ = true;
        QTimer::singleShot(0, this, [this] { close(); });
    }
}

} // namespace b18::app
