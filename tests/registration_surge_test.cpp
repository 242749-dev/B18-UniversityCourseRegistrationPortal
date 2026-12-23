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
using b18::app::ValidationSample;
using b18::app::ValidationState;
using Clock = std::chrono::steady_clock;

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
    constexpr auto firstSyntheticStudent = std::uint64_t{1} << 63;
    qulonglong allocatedStudent = 0;
    qulonglong waitingStudent = 0;
    int waitlistRow = 0;
    for (const auto& frame : window.outcomes) {
        const auto result = *b18::ipc::decode(frame);
        require(result.requestId > 0 && result.requestId <= static_cast<unsigned>(size)
                    && validatedIds.erase(result.requestId) == 1, "missing or duplicate outcome ID");
        require(students.insert(result.studentId).second && result.validation == ValidationStatus::Clear
                    && result.studentId == firstSyntheticStudent + result.requestId - 1
                    && window.requests->item(result.requestId - 1, 1)->text().toULongLong() == result.studentId,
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
                        && waitlist->item(waitlistRow, 1)->text() == QString::fromUtf8(b18::courses[index].name)
                        && waitlist->item(waitlistRow, 2)->text().toInt() == waiting[index],
                    "incorrect waitlist position, course, or student");
            ++waitlistRow;
            if (index == 0) waitingStudent = result.studentId;
        }
    }
    require(waitlist->rowCount() == waitlistRow, "unexpected waitlist rows");
    int totalAllocated = 0;
    for (std::size_t i = 0; i < allocated.size(); ++i) {
        require(allocated[i] == static_cast<int>(b18::seat::rules[i].capacity)
                    && allocated[i] + waiting[i] == size / 4, "seat capacity or cohort count differs");
        totalAllocated += allocated[i];
    }
    if (!timetableProbes) {
        return;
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
            // Qt can still receive outcomes written before the workers stopped.
            bool drained = false;
            QTimer::singleShot(75, &window, [&] { drained = true; });
            require(until([&] { return drained; }), "Qt did not drain buffered outcomes during pause");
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
            const auto verifyUntil = hold.elapsed() + 340;
            require(until([&] { return hold.elapsed() >= verifyUntil; }), "pause hold timed out");
            const auto endHold = surge->timing();
            require(heartbeatMs >= 0 && heartbeatMs < 200, "Qt was unresponsive while the allocator was paused");
            require(window.outcomes.size() == frozen, "registration outcomes arrived during the confirmed pause");
            require(sample.paused && sample.requestsPerSecond == 0 && sample.processed == during.processed
                        && sample.queue == during.queue, "allocator metrics changed during the confirmed pause");
            require(endHold.elapsedSeconds - startHold.elapsedSeconds >= 0.30
                        && endHold.activeSeconds == startHold.activeSeconds, "surge clocks disagreed during pause");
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
            && sample.pending == 0 && window.checked == static_cast<unsigned>(size);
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

void checkValidationPanels(TestWindow& window)
{
    const auto* surge = window.findChild<b18::app::RegistrationSurge*>();
    for (const char* name : {"validationTotals", "validationWorkload", "validationStatus"}) {
        const auto* clashLabel = window.clash->findChild<QLabel*>(name);
        const auto* surgeLabel = surge->findChild<QLabel*>(name);
        require(clashLabel && surgeLabel && clashLabel->text() == surgeLabel->text(),
                "validation metrics differ across panels");
    }
    require(window.clash->findChild<QWidget*>("validationLiveGraph")
                && surge->findChild<QWidget*>("validationLiveGraph"), "validation graph missing");
}

void measureIntegration(TestWindow& window, int size, bool paused, bool runProbes = false)
{
    require(size == 100 || size == 500 || size == 1000, "invalid integration workload size");
    const auto target = static_cast<unsigned>(size);
    auto* surge = window.findChild<b18::app::RegistrationSurge*>();
    auto* navigation = window.findChild<QPushButton*>("moduleNav3");
    require(navigation, "Registration Surge navigation missing");
    navigation->click();
    require(surge->isVisible(), "Registration Surge did not open");
    b18::app::AllocationSample allocation{};
    ValidationSample validation{};
    std::optional<Clock::time_point> allocationEnd, validationEnd, firstAllocation, firstRegistration;
    bool measuringRecovery = false;
    bool sawAllocationRate = false;
    bool sawValidationRate = false;
    QObject observation;
    QObject::connect(window.seat, &b18::seat::SeatTab::allocationMeasured, &observation,
        [&](const b18::app::AllocationSample& sample) {
            allocation = sample;
            sawAllocationRate |= sample.requestsPerSecond > 0;
            if (!allocationEnd && sample.processed == target) {
                allocationEnd = sample.time;
            }
        });
    QObject::connect(window.clash, &b18::clash::ClashTab::validationMeasured, &observation,
        [&](const ValidationSample& sample) {
            validation = sample;
            sawValidationRate |= sample.requestsPerSecond > 0;
            if (!validationEnd && sample.clear + sample.clashes == target) {
                validationEnd = sample.time;
            }
        });
    QObject::connect(window.seat, &b18::seat::SeatTab::allocationReceived, &observation, [&] {
        if (measuringRecovery && !firstAllocation) {
            firstAllocation = Clock::now();
        }
    });
    QObject::connect(window.portal, &b18::portal::PortalTab::registrationFinished, &observation,
        [&](qulonglong, bool interrupted) {
            if (measuringRecovery && !interrupted && !firstRegistration) {
                firstRegistration = Clock::now();
            }
        });

    const auto startedAt = Clock::now();
    window.startWave(size);
    std::cout << std::fixed << std::setprecision(6);
    if (paused) {
        for (int percent : {10, 30, 55}) {
            require(until([&] {
                return window.outcomes.size() >= target * percent / 100 && validation.pending > 0
                    && validation.state == ValidationState::Live;
            }, 90000), "integration workload did not reach the pause checkpoint");
            const auto resolvedBeforePause = window.outcomes.size();
            window.pauseWorkers();
            QElapsedTimer hold;
            hold.start();
            qint64 heartbeatMs = -1;
            QTimer::singleShot(40, &observation, [&] { heartbeatMs = hold.elapsed(); });
            require(until([&] { return hold.elapsed() >= 110; }), "Qt did not drain buffered outcomes");
            const auto heldAllocation = allocation;
            const auto heldValidation = validation;
            const auto frozen = window.outcomes.size();
            const auto frozenSeat = window.seatOutcomes.size();
            const auto holdTiming = surge->timing();
            const auto verifyUntil = hold.elapsed() + 340;
            require(until([&] { return hold.elapsed() >= verifyUntil; }), "integration pause hold timed out");
            require(heartbeatMs >= 0 && heartbeatMs < 200, "GUI heartbeat missed its pause deadline");
            require(window.outcomes.size() == frozen && window.seatOutcomes.size() == frozenSeat,
                    "outcomes changed during the confirmed group pause");
            require(allocation.paused && allocation.requestsPerSecond == 0
                        && allocation.processed == heldAllocation.processed && allocation.queue == heldAllocation.queue,
                    "allocator metrics advanced during the confirmed group pause");
            require(validation.state == ValidationState::Paused && validation.requestsPerSecond == 0
                        && validation.clear == heldValidation.clear && validation.clashes == heldValidation.clashes
                        && validation.backlog == heldValidation.backlog && validation.pending > 0,
                    "validation metrics advanced during the confirmed group pause");
            require(surge->timing().activeSeconds == holdTiming.activeSeconds,
                    "active time advanced during the confirmed group pause");
            checkValidationPanels(window);

            firstAllocation.reset();
            firstRegistration.reset();
            measuringRecovery = true;
            const auto heldMs = hold.elapsed();
            const auto resumeAt = Clock::now();
            window.resumeWorkers();
            require(until([&] {
                return firstAllocation && firstRegistration && !allocation.paused
                    && allocation.processed > heldAllocation.processed && allocation.requestsPerSecond > 0
                    && validation.state == ValidationState::Live && validation.clear > heldValidation.clear
                    && validation.recoveryMs && validation.requestsPerSecond > 0;
            }, 8000), "the pipeline and both live throughputs did not recover");
            measuringRecovery = false;
            const auto recovery = [resumeAt](Clock::time_point time) {
                return std::chrono::duration<double, std::milli>(time - resumeAt).count();
            };
            std::cout << "PAUSE," << percent << ',' << resolvedBeforePause << ',' << heldMs << ',' << heartbeatMs
                      << ',' << recovery(*firstAllocation) << ',' << *validation.recoveryMs << ','
                      << recovery(*firstRegistration) << '\n';
        }
    }

    require(until([&] {
        return window.outcomes.size() == target && window.seatOutcomes.size() == target
            && allocation.processed == target && allocation.pending == 0 && validation.clear == target
            && validation.pending == 0 && window.validationBacklog == 0 && window.start->isEnabled();
    }, 90000), "integrated surge did not drain");
    const auto [elapsed, active] = surge->timing();
    const auto allocated = allocation.allocated;
    const auto waitlisted = allocation.waitlisted;
    require(sawAllocationRate && sawValidationRate && allocation.peakQueue > 0 && validation.peakBacklog > 0
                && allocation.queue == 0 && validation.backlog == 0 && validation.clashes == 0
                && allocationEnd && validationEnd,
            "both live metrics did not reconcile at completion");
    require(window.portal->pendingRegistrations() == 0
                && window.progress->text().contains(QStringLiteral("In flight 0   Resolved %1   Interrupted 0").arg(size))
                && allocated == 44 && allocated + waitlisted == target,
            "surge totals or outstanding registrations disagreed with worker totals");
    require(active > 0 && (paused ? elapsed - active >= 1.35 : elapsed == active)
                && validation.recoveryMs.has_value() == paused,
            "elapsed, active, or recovery timing disagreed with experiment mode");
    checkValidationPanels(window);
    const auto* seatTotals = window.seat->findChild<QLabel*>("allocationTotals");
    const auto* surgeTotals = surge->findChild<QLabel*>("allocationTotals");
    require(seatTotals && surgeTotals && seatTotals->text() == surgeTotals->text()
                && surge->findChild<QWidget*>("allocationLiveGraph"),
            "allocator metrics did not reach the surge panel");
    audit(window, size, false);

    const auto stageSeconds = [startedAt](Clock::time_point time) {
        return std::chrono::duration<double>(time - startedAt).count();
    };
    const auto allocationSeconds = stageSeconds(*allocationEnd);
    const auto validationSeconds = stageSeconds(*validationEnd);
    require(allocationSeconds > 0 && validationSeconds > 0, "invalid worker measurement interval");
    std::cout << "TRIAL," << elapsed << ',' << active << ',' << size / elapsed << ','
              << allocationSeconds << ',' << size / allocationSeconds << ','
              << validationSeconds << ',' << size / validationSeconds << ','
              << allocation.peakQueue << ',' << validation.peakBacklog << ','
              << allocated << ',' << waitlisted << '\n';

    if (runProbes) {
        const auto student = window.requests->item(0, 1)->text().toULongLong();
        require(window.portal->submitRegistration(student, 999) == 0 && window.requests->rowCount() == size,
                "an unknown course entered the pipeline");
        const auto repeatId = window.portal->submitRegistration(student, 101);
        const auto clashId = window.portal->submitRegistration(student, 102);
        require(repeatId && clashId, "could not submit duplicate and conflict probes");
        require(until([&] {
            return window.outcomes.size() == target + 2 && window.seatOutcomes.size() == target + 2
                && allocation.processed == target + 2 && validation.clear == target + 1 && validation.clashes == 1
                && allocation.pending == 0 && validation.pending == 0;
        }), "duplicate and conflict probes did not drain");
        require(allocation.allocated == allocated && allocation.waitlisted == waitlisted
                    && window.outcomes == window.seatOutcomes && window.portal->pendingRegistrations() == 0,
                "duplicate or conflicting registration changed the seat or waitlist totals");
        const auto first = b18::ipc::decode(window.outcomes[target]);
        const auto second = b18::ipc::decode(window.outcomes[target + 1]);
        require(first && second && first->requestId != second->requestId, "missing or duplicate probe outcome");
        for (const auto& result : {*first, *second}) {
            require((result.requestId == repeatId && result.allocation == AllocationStatus::Allocated)
                        || (result.requestId == clashId && result.allocation == AllocationStatus::Skipped),
                    "duplicate or conflicting registration returned the wrong decision");
        }
    }
}

void measureValidation(TestWindow& window, int size, bool paused)
{
    require(size == 100 || size == 500 || size == 1000, "invalid validation workload size");
    ValidationSample sample{};
    bool consistent = true;
    bool sawRate = false;
    std::optional<Clock::time_point> validatedAt;
    const auto startedAt = Clock::now();
    const auto elapsed = [startedAt](Clock::time_point time) {
        return std::chrono::duration<double>(time - startedAt).count();
    };
    std::vector<ValidationSample> trace;
    const auto observer = QObject::connect(window.clash, &b18::clash::ClashTab::validationMeasured, &window,
        [&](const ValidationSample& latest) {
            consistent = consistent && latest.clear >= sample.clear && latest.clear <= static_cast<unsigned>(size)
                && latest.clashes == 0 && latest.peakBacklog >= latest.backlog
                && latest.peakBacklog >= sample.peakBacklog && latest.meanWaitMs >= 0
                && latest.requestsPerSecond >= 0;
            sawRate |= latest.requestsPerSecond > 0;
            if (latest.clear == static_cast<unsigned>(size) && !validatedAt) {
                validatedAt = latest.time;
            }
            sample = latest;
            trace.push_back(latest);
        });
    window.startWave(size);
    if (paused) {
        for (int percent : {10, 30, 55}) {
            require(until([&] {
                return sample.clear >= static_cast<unsigned>(size * percent / 100) && sample.pending > 0
                    && sample.state == ValidationState::Live;
            }, 90000), "validation did not reach pause checkpoint");
            const auto before = sample;
            window.pauseWorkers();
            const auto during = sample;
            const auto holdUntil = Clock::now() + std::chrono::milliseconds(450);
            require(until([&] { return Clock::now() >= holdUntil; }), "pause hold timed out");
            require(sample.state == ValidationState::Paused && sample.requestsPerSecond == 0
                        && sample.pending > 0 && sample.clear == during.clear && sample.backlog == during.backlog
                        && sample.peakBacklog == during.peakBacklog && sample.meanWaitMs == during.meanWaitMs,
                    "worker metrics changed while the validation group was paused");
            checkValidationPanels(window);
            window.resumeWorkers();
            require(until([&] {
                return sample.state == ValidationState::Live && sample.clear > during.clear
                    && sample.recoveryMs && sample.requestsPerSecond > 0;
            }), "validation failed to recover after resume");
            require(*sample.recoveryMs > 0 && *sample.recoveryMs < 4000, "invalid validation recovery time");
            std::cout << "CHECKPOINT " << percent << ' ' << before.clear << ' ' << during.clear << ' ' << sample.clear
                      << ' ' << before.pending << ' ' << during.pending << ' ' << sample.pending
                      << ' ' << before.backlog << ' ' << during.backlog << ' ' << sample.backlog
                      << ' ' << before.requestsPerSecond << ' ' << during.requestsPerSecond << ' '
                      << sample.requestsPerSecond << ' ' << *sample.recoveryMs << '\n';
        }
    }
    require(until([&] {
        return validatedAt && sample.pending == 0 && sample.backlog == 0
            && window.outcomes.size() == static_cast<unsigned>(size)
            && window.seatOutcomes.size() == window.outcomes.size();
    }, 90000), "validation workload did not drain");
    require(consistent && sawRate && sample.peakBacklog > 0 && sample.meanWaitMs > 0,
            "validation totals, throughput or queue metrics failed reconciliation");
    require(paused == sample.recoveryMs.has_value(), "unexpected recovery at end of workload");
    checkValidationPanels(window);
    const auto allocationCount = std::count_if(window.outcomes.begin(), window.outcomes.end(), [](const Frame& frame) {
        return b18::ipc::decode(frame)->allocation == AllocationStatus::Allocated;
    });
    require(allocationCount == 44, "unexpected number of allocations");
    audit(window, size, false);
    QObject::disconnect(observer);

    std::cout << std::fixed << std::setprecision(6) << "VALIDATION_RESULT " << size << ' '
              << (paused ? "paused" : "baseline") << ' ' << elapsed(*validatedAt) << ' '
              << size / elapsed(*validatedAt) << ' ' << sample.clear << ' ' << sample.clashes << ' '
              << sample.peakBacklog << ' ' << sample.meanWaitMs << ' ' << sample.pending << ' ' << sample.backlog
              << ' ' << allocationCount << ' ' << size - allocationCount << '\n';
    for (const auto& point : trace) {
        std::cout << "TRACE " << elapsed(point.time) << ' ' << point.pending << ' ' << point.backlog
                  << ' ' << point.requestsPerSecond << ' ' << static_cast<int>(point.state) << '\n';
    }
}

void validationStale(TestWindow& window)
{
    ValidationSample sample;
    const auto observer = QObject::connect(window.clash, &b18::clash::ClashTab::validationMeasured, &window,
                                            [&](const ValidationSample& latest) { sample = latest; });
    require(until([&] { return sample.state == ValidationState::Live; }), "worker did not report metrics");
    require(kill(window.pids[2], SIGSTOP) == 0, "could not suspend the checker independently");
    require(until([&] { return sample.state == ValidationState::Stale; })
                && sample.requestsPerSecond == 0 && !sample.recoveryMs,
            "missing worker heartbeat did not invalidate throughput");
    checkValidationPanels(window);
    require(window.clash->findChild<QLabel*>("validationStatus")->text().contains("stale"),
            "stale worker metrics were not labeled");
    require(window.portal->submitRegistration(8080, 101) && window.portal->submitRegistration(8080, 102),
            "could not submit concurrent timetable probes");
    require(until([&] { return sample.pending == 2; }), "pending validation did not grow while worker was stale");
    require(kill(window.pids[2], SIGCONT) == 0, "could not continue the checker");
    require(until([&] {
        return sample.state == ValidationState::Live && sample.clear == 1 && sample.clashes == 1
            && sample.pending == 0 && window.outcomes.size() == 2;
    }), "checker did not report one successful validation and one rejected conflict");
    require(window.outcomes == window.seatOutcomes
                && b18::ipc::decode(window.outcomes[0])->allocation == AllocationStatus::Allocated
                && b18::ipc::decode(window.outcomes[1])->allocation == AllocationStatus::Skipped,
            "overlapping registrations were allocated");
    checkValidationPanels(window);
    QObject::disconnect(observer);
}

void validationFailure(TestWindow& window)
{
    ValidationSample sample;
    const auto observer = QObject::connect(window.clash, &b18::clash::ClashTab::validationMeasured, &window,
                                            [&](const ValidationSample& latest) { sample = latest; });
    window.pauseWorkers();
    window.startWave(100);
    require(until([&] { return sample.pending > 0 && sample.state == ValidationState::Paused; }),
            "pending validation grew invisible while paused");
    window.stopButton->click();
    const auto submitted = window.requests->rowCount();
    require(kill(window.pids[2], SIGKILL) == 0, "could not inject validation worker failure");
    require(until([&] {
        return sample.state == ValidationState::Stopped && sample.pending == 0
            && processState(window.pids[2]) == '\0';
    }), "checker exit left stale requests pending");
    require(sample.clear == 0 && sample.clashes == 0 && !sample.recoveryMs && window.outcomes.empty()
                && window.progress->text().endsWith(QStringLiteral("Interrupted %1").arg(submitted)),
            "validation failure counted interrupted work as resolved");
    checkValidationPanels(window);
    QObject::disconnect(observer);
}

void closePaused(TestWindow& window)
{
    ValidationSample validation;
    b18::app::AllocationSample allocation{};
    QObject observation;
    QObject::connect(window.seat, &b18::seat::SeatTab::allocationMeasured, &observation,
                     [&](const b18::app::AllocationSample& latest) { allocation = latest; });
    QObject::connect(window.clash, &b18::clash::ClashTab::validationMeasured, &observation,
                     [&](const ValidationSample& latest) { validation = latest; });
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
    require(until([&] {
        return validation.clear == static_cast<unsigned>(submitted) && validation.clashes == 0
            && validation.pending == 0 && validation.backlog == 0
            && allocation.processed == static_cast<unsigned>(submitted) && allocation.pending == 0;
    }), "shutdown lost worker decisions or left a backlog");
    require(window.outcomes == window.seatOutcomes && window.portal->pendingRegistrations() == 0,
            "shutdown left outstanding registrations");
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
                if (mode == "validation-baseline" || mode == "validation-paused") {
                    measureValidation(window, scenario.toInt(), mode == "validation-paused");
                } else if (mode == "integration-baseline" || mode == "integration-paused" || mode == "integration-check") {
                    measureIntegration(window, scenario.toInt(), mode != "integration-baseline", mode == "integration-check");
                } else {
                    require(mode == "baseline" || mode == "paused", "unknown measurement mode");
                    measure(window, scenario.toInt(), mode == "paused");
                }
                window.close();
                require(until([&] { return !window.isVisible(); }), "measured surge did not close");
            } else if (scenario == "validation-stale" || scenario == "validation-failure") {
                if (scenario == "validation-stale") {
                    validationStale(window);
                } else {
                    validationFailure(window);
                }
                window.close();
                require(until([&] { return !window.isVisible(); }), "validation scenario did not close");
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
