#include "portal_tab.h"
#include "registration_window.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QPushButton>
#include <QTableWidget>
#include <QThread>

#include <csignal>

namespace {

template<class Predicate>
bool waitFor(const char* description, Predicate ready)
{
    QElapsedTimer timer;
    timer.start();
    while (!ready() && timer.elapsed() < 4500) {
        QCoreApplication::processEvents();
        QThread::msleep(5);
    }
    if (!ready()) {
        qWarning("Timed out: %s", description);
        return false;
    }
    return true;
}

QString cell(const QTableWidget& table, int row, int column)
{
    const auto* item = table.item(row, column);
    return item ? item->text() : QString{};
}

int allocationRow(const QTableWidget& table, int request)
{
    for (int row = 0; row < table.rowCount(); ++row) {
        if (cell(table, row, 0).toInt() == request) {
            return row;
        }
    }
    return -1;
}

int historyCount(const QTableWidget& table, int student, const QString& outcome)
{
    int count = 0;
    for (int row = 0; row < table.rowCount(); ++row) {
        count += cell(table, row, 1).toInt() == student && cell(table, row, 3).startsWith(outcome);
    }
    return count;
}

} // namespace

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        return 1;
    }
    b18::app::RegistrationWindow window;
    window.show();
    auto* portal = window.findChild<b18::portal::PortalTab*>();
    auto* requests = window.findChild<QTableWidget*>("portalRequests");
    auto* allocations = window.findChild<QTableWidget*>("seatRequests");
    auto* seats = window.findChild<QTableWidget*>("seatCourses");
    auto* waitlist = window.findChild<QTableWidget*>("seatWaitlist");
    auto* history = window.findChild<QTableWidget*>("clashResults");
    auto* cancel = window.findChild<QPushButton*>("portalCancelRegistration");
    auto* leave = window.findChild<QPushButton*>("portalLeaveWaitlist");
    if (!portal || !requests || !allocations || !seats || !waitlist || !history || !cancel || !leave
        || !waitFor("workers ready", [&] { return portal->canRegister(); })) {
        return 1;
    }

    const auto status = [&](int request) { return cell(*requests, request - 1, 3); };
    const auto position = [&](int request) { return cell(*requests, request - 1, 6).toInt(); };
    const auto outcome = [&](int request) { return cell(*allocations, allocationRow(*allocations, request), 3); };
    const auto counts = [&](int occupied, int available, int waiting) {
        return cell(*seats, 0, 2).toInt() == occupied && cell(*seats, 0, 3).toInt() == available
            && cell(*seats, 0, 4).toInt() == waiting && waitlist->rowCount() == waiting;
    };
    const auto click = [&](int request, QPushButton* action, QPushButton* other) {
        requests->selectRow(request - 1);
        if (!action->isEnabled() || other->isEnabled()) {
            qWarning("Incorrect actions for request %d", request);
            return false;
        }
        action->click();
        return !action->isEnabled();
    };

    for (int student = 1001; student <= 1014; ++student) {
        portal->submitRegistration(student, 101);
    }
    const auto waitingDuplicate = portal->submitRegistration(1011, 101);
    const auto allocatedDuplicate = portal->submitRegistration(1001, 101);
    if (!waitFor("initial allocations and four distinct waitlist positions", [&] {
            return counts(10, 0, 4) && position(11) == 1 && position(12) == 2 && position(13) == 3
                && position(14) == 4 && position(waitingDuplicate) == 1
                && outcome(allocatedDuplicate) == "Already allocated";
        })) {
        for (int row = 0; row < requests->rowCount(); ++row) {
            qWarning() << row + 1 << status(row + 1) << position(row + 1) << outcome(row + 1);
        }
        return 2;
    }

    const auto overlap = portal->submitRegistration(1011, 102);
    if (!click(12, leave, cancel) || !waitFor("leave the middle of the queue and update both tabs", [&] {
            return status(overlap) == "Completed" && status(12) == "Left waitlist" && outcome(12) == "Left waitlist"
                && counts(10, 0, 3) && position(13) == 2 && position(14) == 3
                && cell(*waitlist, 1, 0) == "1013" && cell(*waitlist, 1, 2) == "2";
        })) {
        return 3;
    }

    if (!click(allocatedDuplicate, cancel, leave) || !click(2, cancel, leave)
        || !waitFor("two cancellations promote the first two eligible students", [&] {
            return status(1) == "Cancelled" && status(allocatedDuplicate) == "Cancelled" && status(2) == "Cancelled"
                && outcome(1) == "Cancelled" && outcome(2) == "Cancelled"
                && status(13) == "Completed" && status(14) == "Completed"
                && outcome(13) == "Promoted" && outcome(14) == "Promoted"
                && position(13) == 0 && status(11) == "Waiting list" && position(11) == 1 && counts(10, 0, 1)
                && historyCount(*history, 1001, "Registration reservation released") == 1
                && historyCount(*history, 1011, "Promotion clash") > 0;
        })) {
        return 4;
    }

    const auto newRegistration = portal->submitRegistration(1001, 102);
    const auto rejected = portal->submitRegistration(1013, 102);
    const int priorConflicts = historyCount(*history, 1011, "Promotion clash");
    if (!click(3, cancel, leave) || !waitFor("released timetable, promoted timetable, and vacant seat", [&] {
            return status(newRegistration) == "Completed" && status(rejected) == "Rejected"
                && status(3) == "Cancelled" && counts(9, 1, 1)
                && historyCount(*history, 1011, "Promotion clash") > priorConflicts;
        })) {
        return 5;
    }

    if (!click(overlap, cancel, leave) || !waitFor("cancelling an overlapping course makes the head eligible", [&] {
            return status(overlap) == "Cancelled" && status(11) == "Completed" && status(waitingDuplicate) == "Completed"
                && outcome(11) == "Promoted" && outcome(waitingDuplicate) == "Already allocated"
                && counts(10, 0, 0) && historyCount(*history, 1011, "Promotion check clear") == 1;
        })) {
        return 6;
    }

    if (!click(11, cancel, leave) || !waitFor("cancel with an empty waitlist", [&] {
            return status(11) == "Cancelled" && status(waitingDuplicate) == "Cancelled" && counts(9, 1, 0);
        })) {
        return 7;
    }
    const auto repeat = portal->submitRegistration(1011, 101);
    return waitFor("re-register after cancelling", [&] {
        return status(repeat) == "Completed" && outcome(repeat) == "Allocated" && counts(10, 0, 0);
    }) ? 0 : 8;
}
