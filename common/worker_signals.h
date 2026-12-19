#pragma once

#include <csignal>
#include <pthread.h>

namespace b18 {

inline bool configureWorkerSignals(int refresh, void (*handler)(int),
                                   sigset_t& interruptMask, sigset_t& waitMask)
{
    sigemptyset(&interruptMask);
    sigaddset(&interruptMask, SIGINT);
    auto blocked = interruptMask;
    sigaddset(&blocked, refresh);
    if (pthread_sigmask(SIG_BLOCK, &blocked, &waitMask) != 0) {
        return false;
    }

    // New threads inherit the blocked signals. The main worker thread uses
    // ppoll to unblock just the refresh signal while waiting.
    sigaddset(&waitMask, SIGINT);
    sigdelset(&waitMask, refresh);
    struct sigaction action{};
    sigemptyset(&action.sa_mask);
    action.sa_handler = handler;
    return sigaction(refresh, &action, nullptr) == 0;
}

} // namespace b18
