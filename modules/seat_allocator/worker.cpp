#include "control.h"
#include "scheduling.h"

#include "ipc/pipe_channel.h"
#include "worker_signals.h"

#include <atomic>
#include <condition_variable>
#include <csignal>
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

namespace b18::seat {
namespace {

using ipc::FileDescriptor;
using ipc::IoResult;
constexpr int fifoRetryMs = 25;
constexpr std::size_t allocatorStackSize = 1024 * 1024;

volatile std::sig_atomic_t refreshRequested = 0;

void requestStats(int) noexcept
{
    refreshRequested = 1;
}

struct CourseState {
    struct Registration {
        ipc::AllocationStatus status;
        std::uint64_t position;
    };

    std::uint64_t occupied = 0;
    std::uint64_t waiting = 0;
    std::unordered_map<std::uint64_t, Registration> registrations;
};

class Worker {
public:
    explicit Worker(const std::string& directory)
        : validationPath_(directory + "/clash_to_seat"), resultPath_(directory + "/seat_to_portal") {}

    int run()
    {
        sigset_t interruptMask, waitMask;
        if (!configureWorkerSignals(SIGUSR2, requestStats, interruptMask, waitMask)
            || signal(SIGPIPE, SIG_IGN) == SIG_ERR
            || !nonblocking(STDIN_FILENO) || !nonblocking(STDOUT_FILENO)) {
            return 1;
        }

        FileDescriptor signals(signalfd(-1, &interruptMask, SFD_NONBLOCK | SFD_CLOEXEC));
        stopped_.reset(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC));
        resultsReady_.reset(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC));
        if (!signals || !stopped_ || !resultsReady_ || sem_init(&pending_, 0, 0) != 0) {
            return 1;
        }

        pthread_attr_t attributes;
        const bool haveAttributes = pthread_attr_init(&attributes) == 0;
        pthread_t allocator;
        const bool haveAllocator = haveAttributes
            && pthread_attr_setstacksize(&attributes, allocatorStackSize) == 0
            && pthread_create(&allocator, &attributes, &Worker::allocateEntry, this) == 0;
        pthread_t receiver;
        const bool haveReceiver = haveAllocator
            && pthread_create(&receiver, &attributes, &Worker::receiveEntry, this) == 0;
        if (haveAttributes) {
            pthread_attr_destroy(&attributes);
        }
        if (haveAllocator && pthread_getattr_np(allocator, &attributes) == 0) {
            pthread_attr_getstacksize(&attributes, &stackSize_);
            pthread_attr_destroy(&attributes);
        }

        const bool ok = haveReceiver && watchSignals(signals.get(), waitMask);
        stop();
        if (haveReceiver) {
            pthread_join(receiver, nullptr);
        }
        if (haveAllocator) {
            pthread_join(allocator, nullptr);
        }
        sem_destroy(&pending_);
        return ok ? 0 : 1;
    }

private:
    static bool nonblocking(int descriptor)
    {
        const int flags = fcntl(descriptor, F_GETFL);
        return flags >= 0 && fcntl(descriptor, F_SETFL, flags | O_NONBLOCK) == 0;
    }

    static void wake(int descriptor)
    {
        const std::uint64_t value = 1;
        ssize_t written;
        do {
            written = write(descriptor, &value, sizeof(value));
        } while (written < 0 && errno == EINTR);
    }

    static void* receiveEntry(void* self)
    {
        static_cast<Worker*>(self)->receive();
        return nullptr;
    }

    static void* allocateEntry(void* self)
    {
        static_cast<Worker*>(self)->allocate();
        return nullptr;
    }

    void stop()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_.exchange(true)) {
                return;
            }
        }
        wake(stopped_.get());
        sem_post(&pending_);
        serviceWake_.notify_all();
    }

    bool watchSignals(int signals, const sigset_t& waitMask)
    {
        reportStats();
        pollfd descriptors[]{{signals, POLLIN, 0}, {stopped_.get(), POLLIN, 0}};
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

    bool send(const ipc::Frame& frame)
    {
        while (!stopping_) {
            const auto result = ipc::writeFrame(STDOUT_FILENO, frame);
            if (result == IoResult::FrameReady) {
                return true;
            }
            if (result != IoResult::WouldBlock) {
                break;
            }
            pollfd descriptors[]{{STDOUT_FILENO, POLLOUT, 0}, {stopped_.get(), POLLIN, 0},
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

    void notice(Notice code, std::uint64_t request = 0)
    {
        send({ControlType::Notice, static_cast<std::uint8_t>(code), request});
    }

    void reportStats()
    {
        std::array<Control, courses.size() + 4> snapshot{};
        {
            std::lock_guard<std::mutex> lock(mutex_);
            std::uint8_t activity = ReceiverActive;
            if (busy_) {
                activity |= AllocatorBusy;
            }
            if (clashSeen_) {
                activity |= ClashPeerSeen;
            }
            if (portalConnected_) {
                activity |= PortalConnected;
            }
            snapshot[0] = {ControlType::Stats, activity, jobs_.size(), completed_, stackSize_};
            snapshot[1] = {ControlType::OutputStats, 0, outgoing_.size()};
            for (std::size_t index = 0; index < courses.size(); ++index) {
                snapshot[index + 2] = {ControlType::CourseStats, 0, courses[index].id,
                                       seats_[index].occupied, seats_[index].waiting};
            }
            // Both metrics frames come from the same locked snapshot.
            snapshot[snapshot.size() - 2] = {ControlType::AllocationQueue,
                static_cast<std::uint8_t>(busy_ && !comparing_), peakQueue_,
                static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count())};
            snapshot.back() = {ControlType::AllocationTotals, 0, allocated_, waitlisted_, totalWaitingUs_};
        }
        // Do not block SIGINT processing when the GUI's pipe is full.
        for (const auto& control : snapshot) {
            const auto status = ipc::writeFrame(STDOUT_FILENO, encodeControl(control));
            if (status == IoResult::WouldBlock) {
                return;
            }
            if (status != IoResult::FrameReady) {
                stop();
                return;
            }
        }
    }

    void receive()
    {
        FileDescriptor validation;
        FileDescriptor results;
        ipc::FrameReader guiReader;
        ipc::FrameReader validationReader;
        auto nextInput = Clock::now();
        auto nextOutput = Clock::now();
        while (!stopping_) {
            const auto now = Clock::now();
            if (!validation && now >= nextInput) {
                validation.reset(open(validationPath_.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
                nextInput = now + Milliseconds{fifoRetryMs};
            }
            const bool pendingOutput = hasResults();
            if (!results && now >= nextOutput) {
                results.reset(open(resultPath_.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC));
                portalConnected_ = static_cast<bool>(results);
                nextOutput = now + Milliseconds{fifoRetryMs};
            }

            pollfd descriptors[]{
                {STDIN_FILENO, POLLIN, 0}, {validation.get(), POLLIN, 0},
                {results.get(), static_cast<short>(pendingOutput ? POLLOUT : 0), 0},
                {resultsReady_.get(), POLLIN, 0}, {stopped_.get(), POLLIN, 0},
                {STDOUT_FILENO, 0, 0}
            };
            if (poll(descriptors, sizeof(descriptors) / sizeof(descriptors[0]), fifoRetryMs) < 0) {
                if (errno == EINTR) {
                    continue;
                }
                stop();
                return;
            }
            if (stopping_) {
                return;
            }
            if ((descriptors[3].revents | descriptors[5].revents) & (POLLERR | POLLHUP | POLLNVAL)) {
                stop();
                return;
            }
            if (descriptors[0].revents) {
                readCommands(guiReader);
            }
            if (descriptors[1].revents && !stopping_) {
                readValidations(validation, validationReader);
                if (!validation) {
                    nextInput = Clock::now() + Milliseconds{fifoRetryMs};
                }
            }
            if (descriptors[2].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                results.reset();
                portalConnected_ = false;
                nextOutput = Clock::now() + Milliseconds{fifoRetryMs};
            }
            if (descriptors[3].revents & POLLIN) {
                eventfd_t value;
                int status;
                do {
                    status = eventfd_read(resultsReady_.get(), &value);
                } while (status < 0 && errno == EINTR);
                if (status < 0 && errno != EAGAIN) {
                    stop();
                    return;
                }
            }
            if (results && !stopping_) {
                flushResults(results);
                if (!results) {
                    portalConnected_ = false;
                    nextOutput = Clock::now() + Milliseconds{fifoRetryMs};
                }
            }
        }
    }

    void readCommands(ipc::FrameReader& reader)
    {
        for (int count = 0; count < 128 && !stopping_; ++count) {
            const auto status = reader.next(STDIN_FILENO);
            if (status == IoResult::WouldBlock) {
                return;
            }
            if (status != IoResult::FrameReady) {
                if (status == IoResult::Truncated || status == IoResult::Error) {
                    notice(Notice::BadGuiFrame);
                }
                stop();
                return;
            }
            const auto command = decodeControl(reader.frame());
            if (command && command->type == ControlType::SetPolicy
                && command->detail <= static_cast<std::uint8_t>(Policy::RoundRobin)) {
                std::lock_guard<std::mutex> lock(mutex_);
                policy_ = static_cast<Policy>(command->detail);
            } else if (command && command->type == ControlType::Compare) {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!comparePending_ && !comparing_) {
                    comparePending_ = true;
                    sem_post(&pending_);
                }
            } else {
                notice(Notice::BadGuiFrame);
            }
        }
    }

    void readValidations(FileDescriptor& descriptor, ipc::FrameReader& reader)
    {
        for (int count = 0; count < 128 && !stopping_; ++count) {
            const auto status = reader.next(descriptor.get());
            if (status == IoResult::WouldBlock) {
                return;
            }
            if (status != IoResult::FrameReady) {
                descriptor.reset();
                reader.reset();
                clashSeen_ = false;
                if (status == IoResult::Truncated || status == IoResult::Error) {
                    notice(Notice::BadValidationFrame);
                }
                notice(Notice::ClashDisconnected);
                return;
            }

            clashSeen_ = true;
            const auto request = ipc::decode(reader.frame());
            if (!request || request->type != ipc::MessageType::ValidationResult) {
                notice(Notice::BadValidationFrame);
                continue;
            }
            const auto course = courseIndex(request->courseId);
            if (course == courses.size()) {
                notice(Notice::UnknownCourse, request->requestId);
                continue;
            }
            if (!seenRequests_.insert(request->requestId).second) {
                notice(Notice::DuplicateRequestId, request->requestId);
                continue;
            }
            const auto arrival = Clock::now();
            if (!send({ControlType::Queued, 0, request->requestId, request->studentId, request->courseId})) {
                return;
            }
            {
                std::lock_guard<std::mutex> lock(mutex_);
                jobs_.push_back(makeJob(*request, course, arrival));
                peakQueue_ = std::max(peakQueue_, jobs_.size());
            }
            sem_post(&pending_);
        }
    }

    bool hasResults()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return !outgoing_.empty();
    }

    void flushResults(FileDescriptor& descriptor)
    {
        for (int count = 0; count < 128 && !stopping_; ++count) {
            ipc::Frame frame;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (outgoing_.empty()) {
                    return;
                }
                frame = outgoing_.front();
            }
            const auto status = ipc::writeFrame(descriptor.get(), frame);
            if (status == IoResult::WouldBlock) {
                return;
            }
            if (status != IoResult::FrameReady) {
                descriptor.reset();
                return;
            }
            std::lock_guard<std::mutex> lock(mutex_);
            outgoing_.pop_front();
        }
    }

    bool service(Milliseconds duration)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        return !serviceWake_.wait_for(lock, duration, [this] { return stopping_.load(); });
    }

    void finish(const Job& job)
    {
        auto result = job.request;
        result.type = ipc::MessageType::AllocationResult;
        result.allocation = ipc::AllocationStatus::Skipped;
        bool duplicate = false;
        std::uint64_t position = 0;
        ipc::Frame frame;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (result.validation == ipc::ValidationStatus::Clear) {
                auto& course = seats_[job.course];
                const bool available = course.occupied < rules[job.course].capacity;
                const auto status = available ? ipc::AllocationStatus::Allocated : ipc::AllocationStatus::Waitlisted;
                const auto [registration, inserted] = course.registrations.try_emplace(
                    result.studentId, CourseState::Registration{status, available ? 0 : course.waiting + 1});
                result.allocation = registration->second.status;
                position = registration->second.position;
                duplicate = !inserted;
                if (inserted) {
                    ++(available ? course.occupied : course.waiting);
                    ++(available ? allocated_ : waitlisted_);
                }
            }
            frame = *ipc::encode(result);
            outgoing_.push_back(frame);
            ++completed_;
            totalWaitingUs_ += std::chrono::duration_cast<std::chrono::microseconds>(job.waiting).count();
            busy_ = false;
        }
        wake(resultsReady_.get());
        if (duplicate) {
            notice(Notice::DuplicateRegistration, result.requestId);
        }
        if (position) {
            send({ControlType::WaitlistPosition, 0, result.requestId, position});
        }
        send(frame);
    }

    void allocate()
    {
        while (!stopping_) {
            int result;
            do {
                result = sem_wait(&pending_);
            } while (result < 0 && errno == EINTR);
            if (result < 0) {
                stop();
                return;
            }
            std::optional<Job> job;
            Policy policy;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (stopping_) {
                    return;
                }
                policy = policy_;
                if (comparePending_) {
                    comparePending_ = false;
                    comparing_ = true;
                } else {
                    job = dispatch(jobs_, policy);
                }
                busy_ = true;
            }

            if (!job) {
                compare();
                std::lock_guard<std::mutex> lock(mutex_);
                comparing_ = false;
                busy_ = false;
                continue;
            }

            const auto duration = slice(*job, policy);
            if (!service(duration)) {
                return;
            }
            job->remaining -= duration;
            if (job->remaining == Milliseconds::zero()) {
                finish(*job);
            } else {
                job->enteredQueue = Clock::now();
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    jobs_.push_back(*job);
                    peakQueue_ = std::max(peakQueue_, jobs_.size());
                    busy_ = false;
                }
                sem_post(&pending_);
            }
        }
    }

    void compare()
    {
        constexpr std::array<std::size_t, 12> workload{{1, 3, 0, 2, 1, 0, 3, 2, 0, 1, 3, 2}};
        const auto us = [](Clock::duration time) {
            return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(time).count());
        };
        for (const auto policy : {Policy::Priority, Policy::RoundRobin}) {
            std::deque<Job> jobs;
            const auto arrival = Clock::now();
            for (const auto course : workload) {
                jobs.push_back(makeJob({}, course, arrival));
            }
            Clock::duration waiting{};
            Clock::duration turnaround{};
            auto finishTime = arrival;
            while (!jobs.empty()) {
                auto job = dispatch(jobs, policy);
                const auto duration = slice(job, policy);
                if (!service(duration)) {
                    return;
                }
                job.remaining -= duration;
                finishTime = Clock::now();
                if (job.remaining != Milliseconds::zero()) {
                    job.enteredQueue = finishTime;
                    jobs.push_back(job);
                } else {
                    waiting += job.waiting;
                    turnaround += finishTime - job.arrival;
                }
            }
            const auto elapsed = us(finishTime - arrival);
            if (!send({ControlType::Comparison, static_cast<std::uint8_t>(policy),
                       us(waiting) / workload.size(), us(turnaround) / workload.size(),
                       elapsed == 0 ? 0 : workload.size() * 1000000000ULL / elapsed})) {
                return;
            }
        }
    }

    const std::string validationPath_;
    const std::string resultPath_;
    FileDescriptor stopped_;
    FileDescriptor resultsReady_;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> clashSeen_{false};
    std::atomic<bool> portalConnected_{false};
    std::mutex mutex_;
    std::condition_variable serviceWake_;
    sem_t pending_{};
    std::array<CourseState, courses.size()> seats_{};
    std::deque<Job> jobs_;
    std::deque<ipc::Frame> outgoing_;
    std::unordered_set<std::uint64_t> seenRequests_;
    Policy policy_ = Policy::Priority;
    bool comparePending_ = false;
    bool comparing_ = false;
    bool busy_ = false;
    std::uint64_t completed_ = 0;
    std::uint64_t allocated_ = 0;
    std::uint64_t waitlisted_ = 0;
    std::uint64_t totalWaitingUs_ = 0;
    std::size_t peakQueue_ = 0;
    std::size_t stackSize_ = 0;
};

} // namespace
} // namespace b18::seat

int main(int argc, char* argv[])
{
    if (argc != 2) {
        std::cerr << "Usage: b18_seat_worker FIFO_DIRECTORY\n";
        return 2;
    }
    return b18::seat::Worker(argv[1]).run();
}
