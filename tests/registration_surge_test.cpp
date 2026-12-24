#include "clash_tab.h"
#include "portal_tab.h"
#include "registration_window.h"
#include "seat_tab.h"
#include "seat_allocator/scheduling.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <array>
#include <csignal>
#include <iostream>
#include <set>
#include <stdexcept>
#include <sys/wait.h>
#include <vector>

namespace {

using b18::ipc::AllocationStatus;
using b18::ipc::Frame;
using b18::ipc::ValidationStatus;

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template<class Predicate>
bool until(Predicate done, int timeout = 4000)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < timeout) {
        QApplication::processEvents();
        QThread::msleep(2);
    }
    return done();
}

char processState(pid_t pid)
{
    QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
    if (!stat.open(QIODevice::ReadOnly)) {
        return '\0';
    }
    const auto record = stat.readAll();
    const auto offset = record.lastIndexOf(')') + 2;
    return offset > 1 && offset < record.size() ? record.at(offset) : '\0';
}

struct Neighbor {
    pid_t pid = fork();

    Neighbor()
    {
        if (pid == 0) {
            while (true) {
                pause();
            }
        }
        require(pid > 0, "could not create the unrelated process");
    }

    ~Neighbor()
    {
        kill(pid, SIGKILL);
        while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {
        }
    }
};

class TestWindow : public b18::app::RegistrationWindow {
public:
    TestWindow()
    {
        show();
        require(until([this] { return start->isEnabled(); }), "workers never became ready");
        pgid = findChild<QLabel*>("surgeGroupId")->text().toInt();
        const std::array<const char*, 3> labels{"portalWorkerPid", "seatWorkerPid", "clashPid"};
        for (std::size_t i = 0; i < labels.size(); ++i) {
            pids[i] = findChild<QLabel*>(labels[i])->text().toInt();
            require(pids[i] > 1 && getpgid(pids[i]) == pgid, "incorrect worker PID or PGID");
        }
        require(pgid > 1 && pids[0] == pgid && getpgrp() != pgid, "GUI shares worker PGID");
        require(pids[0] != pids[1] && pids[0] != pids[2] && pids[1] != pids[2], "workers share a PID");

        connect(portal, &b18::portal::PortalTab::allocationReceived, this,
                [this](const Frame& frame) { outcomes.push_back(frame); });
        connect(seat, &b18::seat::SeatTab::allocationReceived, this,
                [this](const Frame& frame) { seatOutcomes.push_back(frame); });
        connect(seat, &b18::seat::SeatTab::allocationProgress, this,
                [this](qulonglong count, qulonglong) { processed = count; });
        connect(clash, &b18::clash::ClashTab::validationProgress, this,
                [this](qulonglong count, qulonglong queued, qulonglong outgoing) {
                    checked = count;
                    validationBacklog = queued + outgoing;
                });
    }

    ~TestWindow() override
    {
        // Disconnect callbacks before destroying the outcome storage they use.
        disconnect(portal, nullptr, this, nullptr);
        disconnect(seat, nullptr, this, nullptr);
        disconnect(clash, nullptr, this, nullptr);
    }

    void startWave(int count)
    {
        findChild<QSpinBox*>("surgeRequestCount")->setValue(count);
        require(start->isEnabled(), "start control unavailable");
        start->click();
    }

    void pauseWorkers()
    {
        require(pauseButton->isEnabled(), "pause control unavailable");
        pauseButton->click();
        require(until([this] {
            return std::all_of(pids.begin(), pids.end(), [](pid_t pid) { return processState(pid) == 'T'; });
        }), "group members did not stop");
    }

    void resumeWorkers()
    {
        require(resumeButton->isEnabled(), "resume control unavailable");
        resumeButton->click();
        require(until([this] {
            return pauseButton->isEnabled() && std::all_of(pids.begin(), pids.end(), [](pid_t pid) {
                return processState(pid) != '\0' && processState(pid) != 'T';
            });
        }), "group members did not resume");
    }

    b18::portal::PortalTab* portal = findChild<b18::portal::PortalTab*>();
    b18::seat::SeatTab* seat = findChild<b18::seat::SeatTab*>();
    b18::clash::ClashTab* clash = findChild<b18::clash::ClashTab*>();
    QPushButton* start = findChild<QPushButton*>("surgeStart");
    QPushButton* pauseButton = findChild<QPushButton*>("surgePause");
    QPushButton* resumeButton = findChild<QPushButton*>("surgeResume");
    QPushButton* stopButton = findChild<QPushButton*>("surgeStop");
    QTableWidget* requests = findChild<QTableWidget*>("portalRequests");
    QLabel* progress = findChild<QLabel*>("surgeProgress");
    std::vector<Frame> outcomes;
    std::vector<Frame> seatOutcomes;
    std::array<pid_t, 3> pids{};
    pid_t pgid = -1;
    qulonglong processed = 0;
    qulonglong checked = 0;
    qulonglong validationBacklog = 0;
};

void audit(TestWindow& window, int size)
{
    const auto* validations = window.findChild<QTableWidget*>("clashResults");
    require(validations->rowCount() == size && window.requests->rowCount() == size,
            "missing or extra portal or timetable rows");
    require(window.outcomes == window.seatOutcomes, "seat and portal outcome streams differ");
    std::set<qulonglong> validatedIds;
    for (int row = 0; row < size; ++row) {
        require(validatedIds.insert(validations->item(row, 0)->text().toULongLong()).second,
                "duplicate timetable request");
        require(validations->item(row, 3)->text() == "Clear", "unique student encountered a timetable clash");
    }

    std::set<std::uint64_t> students;
    std::array<int, b18::courses.size()> allocated{};
    std::array<int, b18::courses.size()> waiting{};
    qulonglong allocatedStudent = 0;
    qulonglong waitingStudent = 0;
    for (const auto& frame : window.outcomes) {
        const auto result = *b18::ipc::decode(frame);
        require(result.requestId > 0 && result.requestId <= static_cast<unsigned>(size)
                    && validatedIds.erase(result.requestId) == 1, "missing or duplicate outcome ID");
        require(students.insert(result.studentId).second && result.validation == ValidationStatus::Clear,
                "duplicate student or unexpected validation");
        const auto index = (result.requestId - 1) % b18::courses.size();
        require(result.courseId == b18::courses[index].id, "course changed in the pipeline");
        if (result.allocation == AllocationStatus::Allocated) {
            ++allocated[index];
            if (index == 0) allocatedStudent = result.studentId;
        } else {
            require(result.allocation == AllocationStatus::Waitlisted, "unexpected seat outcome");
            ++waiting[index];
            if (index == 0) waitingStudent = result.studentId;
        }
    }
    int totalAllocated = 0;
    for (std::size_t i = 0; i < allocated.size(); ++i) {
        require(allocated[i] == static_cast<int>(b18::seat::rules[i].capacity)
                    && allocated[i] + waiting[i] == size / 4, "seat capacity or cohort count differs");
        totalAllocated += allocated[i];
    }

    // Check that the timetable kept allocated seats and released waitlisted reservations.
    require(allocatedStudent && waitingStudent && window.portal->submitRegistration(allocatedStudent, 102)
                && window.portal->submitRegistration(waitingStudent, 102), "could not submit timetable probes");
    require(until([&] { return window.outcomes.size() == static_cast<std::size_t>(size + 2); }),
            "timetable probes did not finish");
    require(b18::ipc::decode(window.outcomes[size])->allocation == AllocationStatus::Skipped
                && b18::ipc::decode(window.outcomes[size + 1])->allocation == AllocationStatus::Waitlisted,
            "allocated and waitlisted students had inconsistent timetables");
    std::cout << size << " requests, " << totalAllocated << " allocated, " << size - totalAllocated
              << " waitlisted, 2 timetable probes passed\n";
}

void wave(TestWindow& window, int size)
{
    Neighbor neighbor;
    if (size == 100) {
        require(setpgid(neighbor.pid, window.pgid) == 0, "could not set up foreign group member");
        window.pauseButton->click();
        require(!window.resumeButton->isEnabled() && processState(neighbor.pid) != 'T',
                "signal reached a group containing an unrelated process");
        require(setpgid(neighbor.pid, getpgrp()) == 0, "could not restore the neighbor's process group");
    }
    window.startWave(size);
    if (size == 100) {
        require(until([&] { return window.requests->rowCount() > 0; }), "surge never submitted requests");
        for (int i = 0; i < 3; ++i) {
            window.pauseWorkers();
            // Deliver frames written before the workers stopped before measuring the pause.
            QApplication::processEvents();
            const auto received = window.outcomes.size();
            bool timerRan = false;
            QTimer::singleShot(75, &window, [&] { timerRan = true; });
            require(until([&] { return timerRan; }), "Qt stopped with the workers");
            require(processState(neighbor.pid) != 'T', "An unrelated process stopped with the workers");
            require(window.outcomes.size() == received, "Portal delivered an outcome while the workers were paused");
            window.resumeWorkers();
        }
    }
    require(until([&] {
        return window.outcomes.size() == static_cast<std::size_t>(size)
            && window.seatOutcomes.size() == static_cast<std::size_t>(size)
            && window.processed == static_cast<unsigned>(size) && window.checked == static_cast<unsigned>(size)
            && window.validationBacklog == 0;
    }, 90000), "surge timed out or reported extra outcomes");
    require(window.progress->text().contains(QStringLiteral("Resolved %1   Interrupted 0").arg(size)),
            "surge progress disagrees with IPC outcomes");
    audit(window, size);
}

void closePaused(TestWindow& window)
{
    window.pauseWorkers();
    window.startWave(1000);
    require(until([&] { return window.requests->rowCount() > 0; }), "surge did not queue while paused");
    window.stopButton->click();
    const auto submitted = window.requests->rowCount();
    require(submitted < 1000 && !window.stopButton->isEnabled(), "generation could not be stopped");
    window.close();
    require(until([&] { return !window.isVisible(); }), "paused window did not close");
    require(window.requests->rowCount() == submitted && window.outcomes.size() == static_cast<unsigned>(submitted),
            "shutdown did not drain the submitted requests");
}

void failPaused(TestWindow& window)
{
    window.pauseWorkers();
    window.startWave(1000);
    require(until([&] { return window.requests->rowCount() > 0; }), "surge did not queue while paused");
    require(kill(window.pgid, SIGKILL) == 0, "could not inject group-leader failure");
    require(until([&] {
        return processState(window.pgid) == '\0' && processState(window.pids[1]) != 'T'
            && processState(window.pids[2]) != 'T' && !window.stopButton->isEnabled();
    }), "leader was not reaped or paused peers were stranded");
    require(window.portal->pendingRegistrations() == 0 && !window.start->isEnabled()
                && window.progress->text().endsWith(QStringLiteral("Interrupted %1").arg(window.requests->rowCount())),
            "interrupted requests were not accounted for");
    window.close();
    require(until([&] { return !window.isVisible(); }), "window did not close after worker failure");
}

} // namespace

int main(int argc, char** argv)
{
    QApplication application(argc, argv);
    signal(SIGPIPE, SIG_IGN);
    try {
        require(argc == 2, "expected a size or shutdown scenario");
        std::array<pid_t, 3> pids{};
        QString directory;
        {
            TestWindow window;
            pids = window.pids;
            directory = window.portal->fifoDirectory();
            require(QFile::exists(directory + "/seat_to_portal"), "FIFO missing");
            const QString scenario = QString::fromLocal8Bit(argv[1]);
            if (scenario == "close") {
                closePaused(window);
            } else if (scenario == "failure") {
                failPaused(window);
            } else {
                wave(window, scenario.toInt());
                window.close();
                require(until([&] { return !window.isVisible(); }), "window did not close after the surge");
            }
        }
        require(!QFile::exists(directory), "FIFO directory survived shutdown");
        for (auto pid : pids) {
            require(processState(pid) == '\0' && waitpid(pid, nullptr, WNOHANG) == -1 && errno == ECHILD,
                    "worker survived shutdown or was not reaped");
        }
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
