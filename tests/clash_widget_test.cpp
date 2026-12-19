#include "clash_tab.h"
#include "portal_tab.h"
#include "seat_tab.h"

#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <csignal>

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    if (argc != 2 || signal(SIGPIPE, SIG_IGN) == SIG_ERR) return 1;
    b18::portal::PortalTab portal;
    b18::seat::SeatTab seat(portal.fifoDirectory());
    b18::clash::ClashTab clash(portal.fifoDirectory());
    QObject::connect(&portal, &b18::portal::PortalTab::allocationReceived, &clash, &b18::clash::ClashTab::settle);
    QObject::connect(&clash, &b18::clash::ClashTab::workerStopped,
                     &portal, &b18::portal::PortalTab::registrationUnavailable);
    clash.resize(1150, 650);
    clash.show();
    auto* pid = clash.findChild<QLabel*>("clashPid");
    auto* policy = clash.findChild<QComboBox*>("clashPolicy");
    auto* chart = clash.findChild<QWidget*>("clashChart");
    auto* history = clash.findChild<QTableWidget*>("clashResults");
    auto* student = portal.findChild<QLineEdit*>("portalStudentId");
    auto* course = portal.findChild<QComboBox*>("portalCourse");
    auto* batch = portal.findChild<QPushButton*>("portalSubmitBatch");
    auto* requests = portal.findChild<QTableWidget*>("portalRequests");
    auto* seats = seat.findChild<QTableWidget*>("seatCourses");
    if (!pid || !policy || !chart || !history || !student || !course || !batch || !requests || !seats) return 2;
    const int child = pid->text().toInt();
    if (child <= 1 || child == getpid() || kill(child, 0)) return 3;

    bool waitlistReceived = false;
    QObject::connect(&portal, &b18::portal::PortalTab::allocationReceived, &app, [&](const b18::ipc::Frame& frame) {
        const auto msg = b18::ipc::decode(frame);
        if (msg && msg->studentId == 610 && msg->allocation == b18::ipc::AllocationStatus::Waitlisted) {
            waitlistReceived = true;
        }
    });
    int step = 0;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &app, [&] {
        if (!step) {
            if (!batch->isEnabled()) return;
            policy->setCurrentIndex(1);
            student->setText("555");
            for (int i = 0; i < 4; ++i) {
                course->setCurrentIndex(i);
                student->returnPressed();
            }
            ++step;
        } else if (step == 1) {
            if (requests->rowCount() != 4 || history->rowCount() != 4) return;
            for (int i = 0; i < 4; ++i) {
                if (requests->item(i, 3)->text() != (i == 1 ? "Rejected" : "Completed")
                    || seats->item(i, 2)->text().toInt() != (i == 1 ? 0 : 1)) return;
            }
            course->setCurrentIndex(0);
            for (int id = 601; id <= 610; ++id) {
                student->setText(QString::number(id));
                student->returnPressed();
            }
            ++step;
        } else if (step == 2) {
            if (!waitlistReceived || requests->item(13, 3)->text() != "Waiting list") return;
            course->setCurrentIndex(1);
            student->returnPressed();
            ++step;
        } else if (step == 3) {
            if (requests->item(14, 3)->text() != "Completed" || seats->item(1, 2)->text() != "1") return;
            course->setCurrentIndex(2);
            student->returnPressed();
            if (!history->item(1, 3)->text().contains("CS-325L") || chart->accessibleDescription().isEmpty()
                || !chart->grab().save(app.arguments().at(1)) || kill(child, SIGKILL)) {
                app.exit(4);
                return;
            }
            ++step;
        } else if (!policy->isEnabled() && pid->text() == "Stopped") {
            app.exit(kill(child, 0) == -1 && errno == ESRCH && !batch->isEnabled()
                         && requests->item(15, 3)->text() == "Interrupted" ? 0 : 5);
        }
    });
    timer.start(25);
    QTimer::singleShot(8000, &app, [&] { app.exit(6); });
    return app.exec();
}
