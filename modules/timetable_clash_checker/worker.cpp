#include "control.h"
#include "timetable.h"
#include "ipc/pipe_channel.h"
#include "worker_signals.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <deque>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <string>
#include <sys/signalfd.h>
#include <unordered_set>

namespace b18::clash {
namespace {

volatile std::sig_atomic_t refreshRequested = 0;

void requestCacheStats(int) noexcept
{
    refreshRequested = 1;
}

} // namespace

using ipc::FileDescriptor;
using ipc::IoResult;

class Worker {
public:
    explicit Worker(std::string directory)
        : input_(directory + "/portal_to_clash"), output_(directory + "/clash_to_seat") {}

    int run()
    {
        sigset_t interruptMask, waitMask;
        if (!configureWorkerSignals(SIGALRM, requestCacheStats, interruptMask, waitMask)
            || signal(SIGPIPE, SIG_IGN) == SIG_ERR
            || !nonblocking(STDIN_FILENO) || !nonblocking(STDOUT_FILENO)) {
            return 1;
        }
        FileDescriptor signals(signalfd(-1, &interruptMask, SFD_NONBLOCK | SFD_CLOEXEC));
        if (!signals || sem_init(&pending_, 0, 0)) {
            return 1;
        }
        pthread_t validator, receiver;
        pthread_attr_t attr;
        bool started = false;
        if (pthread_attr_init(&attr) == 0) {
            started = pthread_attr_setstacksize(&attr, 1024 * 1024) == 0
                && pthread_create(&validator, &attr, [](void* ptr) -> void* {
                    static_cast<Worker*>(ptr)->validate();
                    return nullptr;
                }, this) == 0;
            pthread_attr_destroy(&attr);
        }
        const bool running = started && pthread_create(&receiver, nullptr, [](void* ptr) -> void* {
            static_cast<Worker*>(ptr)->receive();
            return nullptr;
        }, this) == 0;
        if (running) {
            alarm(1);
            pollfd event{signals.get(), POLLIN, 0};
            constexpr timespec timeout{0, 50'000'000};
            while (!stop_) {
                const int count = ppoll(&event, 1, &timeout, &waitMask);
                if (count < 0 && errno != EINTR) break;
                if (count > 0) {
                    signalfd_siginfo interrupt{};
                    if (read(signals.get(), &interrupt, sizeof(interrupt)) != sizeof(interrupt)
                        || interrupt.ssi_signo == SIGINT) break;
                }
                if (refreshRequested) {
                    refreshRequested = 0;
                    report_ = true;
                    alarm(1);
                }
            }
            alarm(0);
        }
        stop_ = true;
        sem_post(&pending_);
        if (running) pthread_join(receiver, nullptr);
        if (started) pthread_join(validator, nullptr);
        sem_destroy(&pending_);
        return running ? 0 : 1;
    }

private:
    using Clock = std::chrono::steady_clock;

    struct Job {
        ipc::Message request;
        Clock::time_point queuedAt;
    };

    static std::uint64_t timestamp(Clock::time_point time)
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(time.time_since_epoch()).count();
    }

    static bool nonblocking(int fd)
    {
        const int flags = fcntl(fd, F_GETFL);
        return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
    }

    void validate()
    {
        pthread_attr_t attr;
        if (pthread_getattr_np(pthread_self(), &attr) == 0) {
            std::lock_guard<std::mutex> lock(mutex_);
            pthread_attr_getstacksize(&attr, &stack_);
            pthread_attr_destroy(&attr);
        }
        while (!stop_) {
            if (sem_wait(&pending_) != 0) {
                if (errno == EINTR) continue;
                stop_ = true;
                break;
            }
            if (stop_) break;
            std::lock_guard<std::mutex> lock(mutex_);
            auto [request, queuedAt] = jobs_.front();
            jobs_.pop_front();
            if (request.type == ipc::MessageType::RegistrationRequest) {
                totalWaitNs_ += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - queuedAt).count();
            }
            const auto conflict = timetable_.reserve(request);
            request.type = request.type == ipc::MessageType::PromotionRequest
                ? ipc::MessageType::PromotionValidation : ipc::MessageType::ValidationResult;
            request.validation = conflict ? ipc::ValidationStatus::Clash : ipc::ValidationStatus::Clear;
            if (conflict) {
                if (request.type == ipc::MessageType::ValidationResult) {
                    ++clashes_;
                }
                gui_.push_back(encodeControl({Type::Conflict, 0, request.requestId, conflict}));
            }
            const auto frame = *ipc::encode(request);
            gui_.push_back(frame);
            results_.push_back(frame);
            if (request.type == ipc::MessageType::ValidationResult) {
                ++validated_;
                lastChecked_ = Clock::now();
            }
            report_ = true;
        }
    }

    void accept(const ipc::Frame& frame, bool fromGui)
    {
        const auto msg = ipc::decode(frame);
        if (fromGui) {
            const auto command = decodeControl(frame);
            if (command && command->type == Type::SetPolicy && command->detail <= 1
                && !command->first && !command->second && !command->third) {
                policy_ = command->detail;
                timetable_.resetCache(static_cast<Policy>(policy_));
                report_ = true;
                return;
            }
            if (msg && (msg->type == ipc::MessageType::AllocationResult
                        || msg->type == ipc::MessageType::PromotionSettlement)) {
                timetable_.settle(*msg);
                return;
            }
            if (msg && indexOf(msg->courseId) < courses.size()) {
                if (msg->type == ipc::MessageType::TimetableRelease) {
                    timetable_.release(*msg);
                    results_.push_back(frame);
                    gui_.push_back(frame);
                    return;
                }
                if (msg->type == ipc::MessageType::PromotionRequest) {
                    jobs_.push_back({*msg, Clock::now()});
                    peakQueue_ = std::max(peakQueue_, jobs_.size());
                    sem_post(&pending_);
                    return;
                }
            }
        } else if (msg && msg->type == ipc::MessageType::RegistrationRequest
                   && indexOf(msg->courseId) < courses.size() && seen_.insert(msg->requestId).second) {
            jobs_.push_back({*msg, Clock::now()});
            peakQueue_ = std::max(peakQueue_, jobs_.size());
            sem_post(&pending_);
            return;
        }
        gui_.push_back(encodeControl({Type::Invalid}));
    }

    bool drain(int fd, ipc::FrameReader& reader, bool fromGui)
    {
        for (int i = 0; i < 64; ++i) {
            const auto status = reader.next(fd);
            if (status == IoResult::WouldBlock) return true;
            if (status != IoResult::FrameReady) {
                if (status == IoResult::Truncated) gui_.push_back(encodeControl({Type::Invalid}));
                return false;
            }
            accept(reader.frame(), fromGui);
        }
        return true;
    }

    static bool flush(int fd, std::deque<ipc::Frame>& queue)
    {
        for (int i = 0; i < 128 && !queue.empty(); ++i) {
            const auto status = ipc::writeFrame(fd, queue.front());
            if (status == IoResult::WouldBlock) return true;
            if (status != IoResult::FrameReady) return false;
            queue.pop_front();
        }
        return true;
    }

    void receive()
    {
        FileDescriptor portal, seat;
        ipc::FrameReader controls, requests;
        // Stop consuming the portal FIFO when either destination falls behind.
        // Keep polling the control pipe so shutdown and seat feedback still work.
        bool pausePortal = false;
        Clock::time_point nextSnapshot;
        while (!stop_) {
            if (!portal) portal.reset(open(input_.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
            if (!seat) seat.reset(open(output_.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC));
            pollfd channels[]{{STDIN_FILENO, POLLIN, 0}, {STDOUT_FILENO, 0, 0},
                              {pausePortal ? -1 : portal.get(), POLLIN, 0}, {seat.get(), 0, 0}};
            if (poll(channels, 4, 10) < 0) {
                if (errno == EINTR) continue;
                break;
            }
            std::lock_guard<std::mutex> lock(mutex_);
            if (channels[1].revents || (channels[0].revents && !drain(0, controls, true))) break;
            if (channels[2].revents && !drain(portal.get(), requests, false)) {
                portal.reset();
                requests.reset();
            }
            if (seat && (channels[3].revents || !flush(seat.get(), results_))) seat.reset();
            if (gui_.size() < 1024) {
                const auto now = Clock::now();
                const bool snapshotDue = now >= nextSnapshot;
                const bool report = report_.exchange(false);
                if (report) {
                    const auto stats = timetable_.metrics();
                    gui_.push_back(encodeControl({Type::Stats, policy_, stats.hits, stats.misses, stats.faults()}));
                    std::uint8_t flags = Receiving;
                    if (!jobs_.empty()) flags |= Validating;
                    if (seat) flags |= Connected;
                    gui_.push_back(encodeControl({Type::Activity, flags, validated_, results_.size(), stack_}));
                }
                if (report || snapshotDue) {
                    gui_.push_back(encodeControl({Type::Backlog, 0, validated_, jobs_.size(), results_.size()}));
                }
                if (snapshotDue) {
                    gui_.push_back(encodeControl({Type::ValidationTotals, 0, validated_ - clashes_, clashes_, totalWaitNs_}));
                    gui_.push_back(encodeControl({Type::ValidationSnapshot, 0, timestamp(now),
                                                  timestamp(lastChecked_), peakQueue_}));
                    nextSnapshot = now + std::chrono::milliseconds(100);
                }
            }
            if (!flush(STDOUT_FILENO, gui_)) break;
            pausePortal = results_.size() + jobs_.size() >= 1024 || gui_.size() >= 1024;
        }
        stop_ = true;
    }

    std::string input_, output_;
    std::atomic<bool> stop_{false}, report_{true};
    std::mutex mutex_;
    sem_t pending_{};
    Timetable timetable_;
    std::deque<Job> jobs_;
    std::deque<ipc::Frame> results_, gui_;
    std::unordered_set<Id> seen_;
    std::uint8_t policy_ = 0;
    Id validated_ = 0, clashes_ = 0;
    std::uint64_t totalWaitNs_ = 0;
    Clock::time_point lastChecked_{};
    std::size_t peakQueue_ = 0;
    std::size_t stack_ = 0;
};

} // namespace b18::clash

int main(int argc, char** argv)
{
    return argc == 2 ? b18::clash::Worker(argv[1]).run() : 2;
}
