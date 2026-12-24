#include "control.h"
#include "scheduling.h"

#include "ipc/pipe_channel.h"
#include "worker_signals.h"

#include <atomic>
#include <condition_variable>
#include <csignal>
#include <deque>
#include <fcntl.h>
#include <iostream>
#include <mutex>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <string>
#include <sys/eventfd.h>
#include <sys/signalfd.h>
#include <unordered_map>
#include <unordered_set>

namespace b18::portal {
namespace {

using ipc::FileDescriptor;
using ipc::IoResult;
constexpr std::size_t schedulerStackSize = 1024 * 1024;
constexpr int fifoRetryMs = 30;

volatile std::sig_atomic_t refreshRequested = 0;

void requestStats(int) noexcept
{
    refreshRequested = 1;
}

class Worker {
public:
    explicit Worker(const std::string& directory)
        : clashPath_(directory + "/portal_to_clash"), seatPath_(directory + "/seat_to_portal") {}

    int run()
    {
        sigset_t interruptMask, waitMask;
        if (!configureWorkerSignals(SIGUSR1, requestStats, interruptMask, waitMask)
            || signal(SIGPIPE, SIG_IGN) == SIG_ERR
            || !nonblocking(STDIN_FILENO) || !nonblocking(STDOUT_FILENO)) {
            return 1;
        }

        FileDescriptor signals(signalfd(-1, &interruptMask, SFD_NONBLOCK | SFD_CLOEXEC));
        stopEvent_.reset(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC));
        if (!signals || !stopEvent_ || sem_init(&pending_, 0, 0) != 0) {
            return 1;
        }

        pthread_attr_t attributes;
        pthread_t scheduler;
        pthread_t receiver;
        const bool haveAttributes = pthread_attr_init(&attributes) == 0;
        const bool haveScheduler = haveAttributes
            && pthread_attr_setstacksize(&attributes, schedulerStackSize) == 0
            && pthread_create(&scheduler, &attributes, &Worker::scheduleEntry, this) == 0;
        if (haveAttributes) {
            pthread_attr_destroy(&attributes);
        }
        if (haveScheduler) {
            pthread_attr_t runningAttributes;
            if (pthread_getattr_np(scheduler, &runningAttributes) == 0) {
                pthread_attr_getstacksize(&runningAttributes, &schedulerStack_);
                pthread_attr_destroy(&runningAttributes);
            }
        }
        const bool haveReceiver = haveScheduler
            && pthread_create(&receiver, nullptr, &Worker::receiveEntry, this) == 0;
        bool ok = haveReceiver;
        if (haveReceiver) {
            ok = watchSignals(signals.get(), waitMask);
        }

        stop();
        if (haveReceiver) {
            pthread_join(receiver, nullptr);
        }
        if (haveScheduler) {
            pthread_join(scheduler, nullptr);
        }
        sem_destroy(&pending_);
        return ok ? 0 : 1;
    }

private:
    static bool nonblocking(int fd)
    {
        const int flags = fcntl(fd, F_GETFL);
        return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
    }

    static void* scheduleEntry(void* argument)
    {
        static_cast<Worker*>(argument)->schedule();
        return nullptr;
    }

    static void* receiveEntry(void* argument)
    {
        static_cast<Worker*>(argument)->receive();
        return nullptr;
    }

    bool watchSignals(int signals, const sigset_t& waitMask)
    {
        reportStats();
        pollfd descriptors[]{{signals, POLLIN, 0}, {stopEvent_.get(), POLLIN, 0}};
        while (!stopping_) {
            const int events = ppoll(descriptors, 2, nullptr, &waitMask);
            if (events < 0 && errno != EINTR) {
                return false;
            }
            if (events > 0 && descriptors[0].revents) {
                signalfd_siginfo interrupt{};
                return read(signals, &interrupt, sizeof(interrupt)) == sizeof(interrupt);
            }
            if (refreshRequested && !stopping_) {
                refreshRequested = 0;
                reportStats();
            }
        }
        return true;
    }

    void stop()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_.exchange(true)) {
                return;
            }
        }
        const std::uint64_t wake = 1;
        ssize_t written;
        do {
            written = write(stopEvent_.get(), &wake, sizeof(wake));
        } while (written < 0 && errno == EINTR);
        sem_post(&pending_);
        serviceWake_.notify_all();
    }

    bool send(const ipc::Frame& frame)
    {
        while (!stopping_) {
            const auto status = ipc::writeFrame(STDOUT_FILENO, frame);
            if (status == IoResult::FrameReady) {
                return true;
            }
            if (status != IoResult::WouldBlock) {
                break;
            }
            pollfd descriptors[]{{STDOUT_FILENO, POLLOUT, 0}, {stopEvent_.get(), POLLIN, 0},
                                 {STDIN_FILENO, 0, 0}};
            // A full output pipe must not hide loss of the GUI input writer.
            if (poll(descriptors, 3, -1) < 0 && errno != EINTR) {
                break;
            }
            if (descriptors[2].revents) {
                break;
            }
        }
        stop();
        return false;
    }

    bool send(Control control) { return send(encodeControl(control)); }
    void notify(Notice notice) { send({ControlType::Notice, static_cast<std::uint8_t>(notice)}); }

    void reportStats()
    {
        Control stats{ControlType::Stats};
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stats.detail = ReceiverActive;
            if (busy_) {
                stats.detail |= SchedulerBusy;
            }
            if (clashConnected_) {
                stats.detail |= ClashConnected;
            }
            if (seatPeerSeen_) {
                stats.detail |= SeatPeerSeen;
            }
            stats.first = jobs_.size();
            stats.second = serviced_;
            stats.third = schedulerStack_;
        }

        // Keep signal processing responsive if the GUI stops reading.
        const auto result = ipc::writeFrame(STDOUT_FILENO, encodeControl(stats));
        if (result != IoResult::FrameReady && result != IoResult::WouldBlock) {
            stop();
        }
    }

    void receive()
    {
        ipc::FrameReader gui;
        ipc::FrameReader seatReader;
        FileDescriptor seat;
        FileDescriptor clash;
        std::deque<ipc::Message> outgoing;
        std::unordered_map<std::uint64_t, ipc::Message> awaiting;
        auto nextSeatOpen = Clock::now();
        auto nextClashOpen = Clock::now();
        bool reportedUnavailable = false;

        while (!stopping_) {
            if (!seat && Clock::now() >= nextSeatOpen) {
                seat.reset(open(seatPath_.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
                nextSeatOpen = Clock::now() + Milliseconds{fifoRetryMs};
            }
            {
                std::lock_guard<std::mutex> lock(mutex_);
                while (!servicedJobs_.empty()) {
                    outgoing.push_back(servicedJobs_.front());
                    servicedJobs_.pop_front();
                }
            }
            forward(outgoing, awaiting, clash, nextClashOpen, reportedUnavailable);

            pollfd descriptors[]{
                {STDIN_FILENO, POLLIN, 0}, {seat.get(), POLLIN, 0},
                {stopEvent_.get(), POLLIN, 0}, {clash.get(), 0, 0}, {STDOUT_FILENO, 0, 0}
            };
            const int events = poll(descriptors, 5, fifoRetryMs);
            if (events < 0) {
                if (errno == EINTR) {
                    continue;
                }
                stop();
                break;
            }
            if (stopping_) {
                break;
            }
            if (descriptors[4].revents) {
                stop();
                break;
            }
            if (descriptors[3].revents) {
                clash.reset();
                clashConnected_ = false;
                if (!reportedUnavailable) {
                    reportedUnavailable = true;
                    notify(Notice::ClashUnavailable);
                }
            }
            if (descriptors[0].revents) {
                readGui(gui);
            }
            if (descriptors[1].revents && !stopping_) {
                readSeat(seat, seatReader, awaiting);
                if (!seat) {
                    nextSeatOpen = Clock::now() + Milliseconds{fifoRetryMs};
                }
            }
        }
    }

    void readGui(ipc::FrameReader& reader)
    {
        for (int frame = 0; frame < 128 && !stopping_; ++frame) {
            switch (reader.next(STDIN_FILENO)) {
            case IoResult::FrameReady:
                accept(reader.frame());
                break;
            case IoResult::WouldBlock:
                return;
            case IoResult::Truncated:
                notify(Notice::BadGuiFrame);
                [[fallthrough]];
            case IoResult::Closed:
            case IoResult::Error:
                stop();
                return;
            }
        }
    }

    void accept(const ipc::Frame& frame)
    {
        if (const auto message = ipc::decode(frame);
            message && message->type == ipc::MessageType::RegistrationRequest) {
            if (!seen_.insert(message->requestId).second) {
                notify(Notice::DuplicateRequest);
                return;
            }
            const auto* course = findCourse(message->courseId);
            if (!course) {
                send({ControlType::Rejected, 0, message->requestId});
                return;
            }
            {
                std::lock_guard<std::mutex> lock(mutex_);
                jobs_.push_back({*message, Clock::now(), course->service});
            }
            sem_post(&pending_);
            return;
        }

        const auto control = decodeControl(frame);
        if (control && control->type == ControlType::SetPolicy
            && control->detail <= static_cast<std::uint8_t>(Policy::Sjf)) {
            std::lock_guard<std::mutex> lock(mutex_);
            policy_ = static_cast<Policy>(control->detail);
        } else if (control && control->type == ControlType::Compare) {
            bool accepted;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                accepted = !comparisonPending_ && !comparisonRunning_;
                if (accepted) {
                    comparisonPending_ = true;
                }
            }
            notify(accepted ? Notice::ComparisonQueued : Notice::ComparisonAlreadyQueued);
            if (accepted) {
                sem_post(&pending_);
            }
        } else {
            notify(Notice::BadGuiFrame);
        }
    }

    void forward(std::deque<ipc::Message>& outgoing,
                 std::unordered_map<std::uint64_t, ipc::Message>& awaiting,
                 FileDescriptor& clash, Clock::time_point& nextOpen, bool& reportedUnavailable)
    {
        if (!outgoing.empty() && !clash && Clock::now() >= nextOpen) {
            clash.reset(open(clashPath_.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC));
            nextOpen = Clock::now() + Milliseconds{fifoRetryMs};
            clashConnected_ = static_cast<bool>(clash);
            if (!clash && !reportedUnavailable) {
                reportedUnavailable = true;
                notify(Notice::ClashUnavailable);
            }
        }

        for (int count = 0; count < 128 && clash && !outgoing.empty() && !stopping_; ++count) {
            const auto& request = outgoing.front();
            const auto result = ipc::writeFrame(clash.get(), *ipc::encode(request));
            if (result == IoResult::WouldBlock) {
                return;
            }
            if (result != IoResult::FrameReady) {
                clash.reset();
                clashConnected_ = false;
                if (!reportedUnavailable) {
                    reportedUnavailable = true;
                    notify(Notice::ClashUnavailable);
                }
                return;
            }
            reportedUnavailable = false;
            awaiting.emplace(request.requestId, request);
            send({ControlType::Forwarded, 0, request.requestId});
            outgoing.pop_front();
        }
    }

    void readSeat(FileDescriptor& seat, ipc::FrameReader& reader,
                  std::unordered_map<std::uint64_t, ipc::Message>& awaiting)
    {
        for (int count = 0; count < 128 && !stopping_; ++count) {
            const auto status = reader.next(seat.get());
            if (status == IoResult::WouldBlock) {
                return;
            }
            if (status != IoResult::FrameReady) {
                const bool disconnected = status == IoResult::Closed || status == IoResult::Truncated;
                seatPeerSeen_ = false;
                seat.reset();
                reader.reset();
                if (status == IoResult::Truncated || status == IoResult::Error) {
                    notify(Notice::BadSeatFrame);
                }
                if (disconnected) {
                    notify(Notice::SeatDisconnected);
                }
                return;
            }

            seatPeerSeen_ = true;
            const auto result = ipc::decode(reader.frame());
            if (result && (result->type == ipc::MessageType::RegistrationUpdate
                           || result->type == ipc::MessageType::TimetableRelease
                           || result->type == ipc::MessageType::PromotionRequest
                           || result->type == ipc::MessageType::PromotionSettlement)) {
                send(reader.frame());
                continue;
            }
            if (!result || result->type != ipc::MessageType::AllocationResult) {
                notify(Notice::BadSeatFrame);
                continue;
            }

            const auto found = awaiting.find(result->requestId);
            if (found == awaiting.end() || found->second.studentId != result->studentId
                || found->second.courseId != result->courseId) {
                notify(Notice::UnknownResult);
                continue;
            }
            send(reader.frame());
            awaiting.erase(found);
        }
    }

    bool service(Milliseconds duration)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        return !serviceWake_.wait_for(lock, duration, [this] { return stopping_.load(); });
    }

    void schedule()
    {
        for (;;) {
            int result;
            do {
                result = sem_wait(&pending_);
            } while (result < 0 && errno == EINTR);
            if (result < 0) {
                stop();
                return;
            }

            std::optional<Job> job;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (stopping_) {
                    return;
                }
                if (!jobs_.empty()) {
                    const auto selected = selectJob(jobs_, policy_);
                    job = jobs_[selected];
                    jobs_.erase(jobs_.begin() + selected);
                } else {
                    comparisonPending_ = false;
                    comparisonRunning_ = true;
                }
                busy_ = true;
            }

            if (job) {
                const auto start = Clock::now();
                if (!service(job->service)) {
                    return;
                }
                const auto finish = Clock::now();
                if (!send({ControlType::Serviced, 0, job->request.requestId,
                           microseconds(start - job->arrival), microseconds(finish - job->arrival)})) {
                    return;
                }
                std::lock_guard<std::mutex> lock(mutex_);
                ++serviced_;
                servicedJobs_.push_back(job->request);
                busy_ = false;
            } else {
                comparePolicies();
                std::lock_guard<std::mutex> lock(mutex_);
                comparisonRunning_ = false;
                busy_ = false;
            }
        }
    }

    void comparePolicies()
    {
        constexpr std::array<std::size_t, 12> workload{{2, 0, 3, 1, 2, 0, 3, 1, 2, 0, 3, 1}};
        for (const auto policy : {Policy::Fcfs, Policy::Sjf}) {
            std::vector<Job> remaining;
            remaining.reserve(workload.size());
            const auto arrival = Clock::now();
            for (const auto index : workload) {
                remaining.push_back({{}, arrival, courses[index].service});
            }
            Measurements measurements;
            while (!remaining.empty()) {
                const auto selected = selectJob(remaining, policy);
                const auto job = remaining[selected];
                remaining.erase(remaining.begin() + selected);
                const auto start = Clock::now();
                if (!service(job.service)) {
                    return;
                }
                measurements.record(job, start, Clock::now());
            }
            const auto metrics = measurements.metrics();
            if (!send({ControlType::Comparison, static_cast<std::uint8_t>(policy),
                       metrics.meanWaitingUs, metrics.meanTurnaroundUs,
                       metrics.throughputMilliPerSecond})) {
                return;
            }
        }
    }

    const std::string clashPath_;
    const std::string seatPath_;
    FileDescriptor stopEvent_;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> clashConnected_{false};
    std::atomic<bool> seatPeerSeen_{false};
    std::mutex mutex_;
    std::condition_variable serviceWake_;
    sem_t pending_{};
    Policy policy_ = Policy::Fcfs;
    std::vector<Job> jobs_;
    std::deque<ipc::Message> servicedJobs_;
    std::unordered_set<std::uint64_t> seen_;
    bool comparisonPending_ = false;
    bool comparisonRunning_ = false;
    bool busy_ = false;
    std::uint64_t serviced_ = 0;
    std::size_t schedulerStack_ = 0;
};

} // namespace
} // namespace b18::portal

int main(int argc, char* argv[])
{
    if (argc != 2) {
        std::cerr << "Usage: b18_portal_worker FIFO_DIRECTORY\n";
        return 2;
    }
    return b18::portal::Worker(argv[1]).run();
}
