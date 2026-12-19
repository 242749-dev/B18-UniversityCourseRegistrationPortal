#include "clash_tab.h"
#include "portal_tab.h"
#include "registration_surge.h"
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
#include <iomanip>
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

void audit(TestWindow& window, int size, bool timetableProbes = true)
{
    const auto* validations = window.findChild<QTableWidget*>("clashResults");
    const auto* waitlist = window.findChild<QTableWidget*>("seatWaitlist");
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
    int waitlistRow = 0;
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
            require(waitlistRow < waitlist->rowCount()
                        && waitlist->item(waitlistRow, 0)->text().toULongLong() == result.studentId
                        && waitlist->item(waitlistRow, 2)->text().toInt() == waiting[index],
                    "incorrect per-course waitlist position or student");
            ++waitlistRow;
            if (index == 0) waitingStudent = result.studentId;
        }
    }
    require(waitlist->rowCount() == waitlistRow, "unexpected waitlist rows");
    if (!timetableProbes) {
        return;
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
            const auto received = window.outcomes.size();
            bool timerRan = false;
            QTimer::singleShot(75, &window, [&] { timerRan = true; });
            require(until([&] { return timerRan; }) && window.outcomes.size() == received
                        && processState(neighbor.pid) != 'T', "Qt or unrelated process stopped with the workers");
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

void measure(TestWindow& window, int size, bool paused)
{
    auto* surge = window.findChild<b18::app::RegistrationSurge*>();
    b18::app::AllocationSample sample{};
    bool sawThroughput = false;
    bool consistent = true;
    const auto observer = QObject::connect(window.seat, &b18::seat::SeatTab::allocationMeasured, &window,
        [&](const b18::app::AllocationSample& latest) {
            consistent = consistent && latest.processed >= sample.processed
                && latest.allocated + latest.waitlisted <= latest.processed
                && latest.pending >= latest.queue && latest.pending <= latest.queue + 1
                && latest.peakQueue >= latest.queue && latest.peakQueue >= sample.peakQueue
                && latest.meanWaitMs >= 0 && latest.requestsPerSecond >= 0;
            sawThroughput = sawThroughput || latest.requestsPerSecond > 0;
            sample = latest;
        });
    window.startWave(size);
    qint64 slowestHeartbeatMs = 0;
    if (paused) {
        for (int percent : {10, 30, 55}) {
            require(until([&] { return window.outcomes.size() >= static_cast<unsigned>(size * percent / 100); },
                          90000), "processing did not reach pause checkpoint");
            const auto before = sample;
            window.pauseWorkers();
            QElapsedTimer hold;
            hold.start();
            qint64 heartbeatMs = -1;
            QTimer::singleShot(40, &window, [&] { heartbeatMs = hold.elapsed(); });
            require(until([&] { return hold.elapsed() >= 110; }), "pause did not service Qt events");
            const auto during = sample;
            const auto frozen = window.outcomes.size();
            const auto startHold = surge->timing();
            require(until([&] { return hold.elapsed() >= 450; }), "pause hold timed out");
            const auto endHold = surge->timing();
            require(heartbeatMs >= 0 && heartbeatMs < 200 && window.outcomes.size() == frozen
                        && sample.paused && sample.requestsPerSecond == 0 && sample.processed == during.processed
                        && sample.queue == during.queue
                        && endHold.elapsedSeconds - startHold.elapsedSeconds >= 0.30
                        && endHold.activeSeconds == startHold.activeSeconds,
                    "workers progressed while paused, active time advanced, or Qt was unresponsive");
            slowestHeartbeatMs = std::max(slowestHeartbeatMs, heartbeatMs);
            window.resumeWorkers();
            require(until([&] { return window.outcomes.size() > frozen; }, 8000),
                    "registration pipeline did not resume");
            require(until([&] {
                return !sample.paused && sample.processed > during.processed && sample.requestsPerSecond > 0;
            }, 8000), "allocator throughput did not recover");
            std::cout << "pause at " << percent << "%, processed before/during/after "
                      << before.processed << '/' << during.processed << '/' << sample.processed
                      << ", queue " << before.queue << '/' << during.queue << '/' << sample.queue
                      << ", requests/s " << before.requestsPerSecond << '/' << during.requestsPerSecond
                      << '/' << sample.requestsPerSecond << '\n';
        }
    }
    require(until([&] {
        return window.outcomes.size() == static_cast<unsigned>(size)
            && window.seatOutcomes.size() == static_cast<unsigned>(size) && sample.processed == static_cast<unsigned>(size)
            && sample.pending == 0;
    }, 90000), "workload did not drain");
    const auto measured = sample;
    const auto [elapsed, active] = surge->timing();
    require(consistent && sawThroughput && measured.allocated == 44
                && measured.waitlisted == static_cast<unsigned>(size - 44)
                && measured.peakQueue > 0 && measured.queue == 0 && measured.meanWaitMs > 0,
            "allocation metrics did not reconcile with workload");
    require(active > 0 && (paused ? elapsed - active >= 1.3 : elapsed == active),
            "elapsed and active timings disagree with pause schedule");
    const auto* seatTotals = window.seat->findChild<QLabel*>("allocationTotals");
    const auto* surgeTotals = surge->findChild<QLabel*>("allocationTotals");
    require(seatTotals && surgeTotals && seatTotals->text() == surgeTotals->text()
                && surgeTotals->text().contains(QStringLiteral("Processed %1").arg(size))
                && window.seat->findChild<QWidget*>("allocationLiveGraph")
                && surge->findChild<QWidget*>("allocationLiveGraph"),
            "live metrics or graph missing from a panel");
    audit(window, size, false);
    std::cout << std::fixed << std::setprecision(3) << "RESULT " << size << (paused ? " paused" : " baseline")
              << " elapsed_s=" << elapsed << " active_s=" << active
              << " elapsed_rps=" << size / elapsed << " active_rps=" << size / active
              << " allocated=" << measured.allocated << " waitlisted=" << measured.waitlisted
              << " peak_queue=" << measured.peakQueue << " mean_wait_ms=" << measured.meanWaitMs
              << " final_pending=" << measured.pending << " final_queue=" << measured.queue
              << " max_heartbeat_ms=" << slowestHeartbeatMs << '\n';
    if (size == 100 && paused) {
        const auto first = b18::ipc::decode(*std::find_if(window.outcomes.begin(), window.outcomes.end(),
            [](const Frame& frame) {
                const auto result = b18::ipc::decode(frame);
                return result->courseId == 101 && result->allocation == AllocationStatus::Allocated;
            }));
        require(window.portal->submitRegistration(first->studentId, 101)
                    && until([&] { return window.outcomes.size() == 101; })
                    && window.portal->submitRegistration(first->studentId, 102),
                "could not submit duplicate and clash probes");
        require(until([&] { return sample.processed == 102 && window.outcomes.size() == 102; })
                    && sample.allocated == measured.allocated && sample.waitlisted == measured.waitlisted
                    && b18::ipc::decode(window.outcomes[100])->allocation == AllocationStatus::Allocated
                    && b18::ipc::decode(window.outcomes[101])->allocation == AllocationStatus::Skipped,
                "duplicate or skipped decisions incorrectly changed allocation totals");
    }
    QObject::disconnect(observer);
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
        require(argc == 2 || argc == 3, "expected a size or shutdown scenario and optional measurement mode");
        std::array<pid_t, 3> pids{};
        QString directory;
        {
            TestWindow window;
            pids = window.pids;
            directory = window.portal->fifoDirectory();
            require(QFile::exists(directory + "/seat_to_portal"), "FIFO missing");
            const QString scenario = QString::fromLocal8Bit(argv[1]);
            if (argc == 3) {
                const QString mode = QString::fromLocal8Bit(argv[2]);
                require(mode == "baseline" || mode == "paused", "unknown measurement mode");
                measure(window, scenario.toInt(), mode == "paused");
                window.close();
                require(until([&] { return !window.isVisible(); }), "measured surge did not close");
            } else if (scenario == "close") {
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
