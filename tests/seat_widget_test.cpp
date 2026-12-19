#include "portal_tab.h"
#include "seat_tab.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>

#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    if (application.arguments().size() != 2 || signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        return 1;
    }

    b18::portal::PortalTab portal;
    b18::seat::SeatTab seat(portal.fifoDirectory());
    seat.resize(1150, 680);
    seat.show();
    auto* student = portal.findChild<QLineEdit*>(QStringLiteral("portalStudentId"));
    auto* portalSubmit = portal.findChild<QPushButton*>(QStringLiteral("portalSubmitBatch"));
    const auto* portalRequests = portal.findChild<QTableWidget*>(QStringLiteral("portalRequests"));
    auto* policy = seat.findChild<QComboBox*>(QStringLiteral("seatPolicy"));
    auto* benchmark = seat.findChild<QPushButton*>(QStringLiteral("seatCompare"));
    const auto* pidLabel = seat.findChild<QLabel*>(QStringLiteral("seatWorkerPid"));
    const auto* courses = seat.findChild<QTableWidget*>(QStringLiteral("seatCourses"));
    const auto* requests = seat.findChild<QTableWidget*>(QStringLiteral("seatRequests"));
    const auto* waitlist = seat.findChild<QTableWidget*>(QStringLiteral("seatWaitlist"));
    auto* chart = seat.findChild<QWidget*>(QStringLiteral("seatPerformanceChart"));
    if (!student || !portalSubmit || !portalRequests || !policy || !benchmark || !pidLabel
        || !courses || !requests || !waitlist || !chart || portal.fifoDirectory().isEmpty()) {
        return 1;
    }

    const QDir directory(portal.fifoDirectory());
    const auto validationPath = QFile::encodeName(directory.filePath(QStringLiteral("clash_to_seat")));
    const auto requestPath = QFile::encodeName(directory.filePath(QStringLiteral("portal_to_clash")));
    b18::ipc::FileDescriptor upstream(open(requestPath.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
    if (!upstream) {
        return 1;
    }

    b18::ipc::FileDescriptor downstream;
    b18::ipc::FrameReader reader;
    int child = -1;
    int validated = 0;
    bool submitted = false;
    bool killed = false;
    QTimer check;
    QObject::connect(&check, &QTimer::timeout, &application, [&] {
        if (killed) {
            if (!policy->isEnabled()) {
                int status = 0;
                const bool reaped = waitpid(child, &status, WNOHANG) == -1 && errno == ECHILD;
                application.exit(reaped && !benchmark->isEnabled()
                                      && pidLabel->text().contains(QStringLiteral("stopped")) ? 0 : 1);
            }
            return;
        }
        if (!submitted) {
            if (!portalSubmit->isEnabled() || !policy->isEnabled()) {
                return;
            }
            downstream.reset(open(validationPath.constData(), O_WRONLY | O_NONBLOCK | O_CLOEXEC));
            if (!downstream) {
                return;
            }
            child = pidLabel->text().toInt();
            if (child <= 0 || child == getpid() || kill(child, 0) != 0) {
                application.exit(1);
                return;
            }
            policy->setCurrentIndex(1);
            benchmark->click();
            for (int index = 1; index <= 11; ++index) {
                student->setText(QString::number(700000 + index));
                QMetaObject::invokeMethod(student, "returnPressed");
            }
            submitted = true;
        }
        while (validated < 11 && reader.next(upstream.get()) == b18::ipc::IoResult::FrameReady) {
            auto request = b18::ipc::decode(reader.frame());
            if (!request || request->type != b18::ipc::MessageType::RegistrationRequest) {
                application.exit(1);
                return;
            }
            request->type = b18::ipc::MessageType::ValidationResult;
            request->validation = b18::ipc::ValidationStatus::Clear;
            if (b18::ipc::writeFrame(downstream.get(), *b18::ipc::encode(*request))
                != b18::ipc::IoResult::FrameReady) {
                application.exit(1);
                return;
            }
            ++validated;
        }
        if (requests->rowCount() != 11 || !benchmark->isEnabled()
            || !chart->accessibleDescription().contains(QStringLiteral("Priority"))
            || !chart->accessibleDescription().contains(QStringLiteral("Round Robin"))
            || waitlist->rowCount() != 1 || waitlist->item(0, 2)->text() != QStringLiteral("1")
            || courses->item(0, 4)->text() != QStringLiteral("1")) {
            return;
        }

        int completed = 0;
        int waiting = 0;
        int allocated = 0;
        int waitlisted = 0;
        for (int row = 0; row < 11; ++row) {
            const auto portalStatus = portalRequests->item(row, 3)->text();
            completed += portalStatus == QStringLiteral("Completed");
            waiting += portalStatus == QStringLiteral("Waiting list");
            const auto seatStatus = requests->item(row, 3)->text();
            allocated += seatStatus == QStringLiteral("Allocated");
            waitlisted += seatStatus == QStringLiteral("Waitlisted");
        }
        if (completed + waiting != 11 || allocated + waitlisted != 11) {
            return;
        }
        if (completed != 10 || allocated != 10 || courses->item(0, 2)->text() != QStringLiteral("10")
            || courses->item(0, 3)->text() != QStringLiteral("0")
            || !chart->grab().save(application.arguments().at(1)) || kill(child, SIGKILL) != 0) {
            application.exit(1);
            return;
        }
        killed = true;
    });
    check.start(20);
    QTimer::singleShot(7000, &application, [&] {
        qWarning("Timed out waiting for Seat Allocator results, benchmark, or worker shutdown.");
        application.exit(1);
    });
    return application.exec();
}
