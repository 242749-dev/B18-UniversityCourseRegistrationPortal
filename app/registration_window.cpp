#include "registration_window.h"

#include "clash_tab.h"
#include "portal_tab.h"
#include "registration_surge.h"
#include "seat_tab.h"

#include <QCloseEvent>
#include <QTabWidget>
#include <QTimer>

namespace b18::app {

RegistrationWindow::RegistrationWindow()
{
    setWindowTitle(QStringLiteral("B18 University Course Registration Portal"));
    resize(1200, 740);

    auto* tabs = new QTabWidget(this);
    portal_ = new portal::PortalTab(tabs, &workers_);
    seat_ = new seat::SeatTab(portal_->fifoDirectory(), tabs, &workers_);
    clash_ = new clash::ClashTab(portal_->fifoDirectory(), tabs, &workers_);
    surge_ = new RegistrationSurge(*portal_, *seat_, *clash_, workers_, tabs);
    tabs->addTab(portal_, tr("Student Portal"));
    tabs->addTab(seat_, tr("Seat Allocator"));
    tabs->addTab(clash_, tr("Timetable Clash Checker"));
    tabs->addTab(surge_, tr("Registration Surge"));
    setCentralWidget(tabs);

    connect(portal_, &portal::PortalTab::allocationReceived, clash_, &clash::ClashTab::settle);
    connect(portal_, &portal::PortalTab::registrationSubmitted, clash_, &clash::ClashTab::validationSubmitted);
    connect(portal_, &portal::PortalTab::registrationFinished, clash_, [this](qulonglong id, bool interrupted) {
        if (interrupted) {
            clash_->validationInterrupted(id);
        }
    });
    connect(seat_, &seat::SeatTab::workerStopped, portal_, &portal::PortalTab::registrationUnavailable);
    connect(clash_, &clash::ClashTab::workerStopped, portal_, &portal::PortalTab::registrationUnavailable);
    connect(portal_, &portal::PortalTab::registrationFinished, this, [this] { finishClosing(); });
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
    if (closing_ && !drained_ && portal_->pendingRegistrations() == 0) {
        drained_ = true;
        QTimer::singleShot(0, this, [this] { close(); });
    }
}

} // namespace b18::app
