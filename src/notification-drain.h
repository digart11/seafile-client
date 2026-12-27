#ifndef SEAFILE_CLIENT_NOTIFICATION_DRAIN_H
#define SEAFILE_CLIENT_NOTIFICATION_DRAIN_H

#include <chrono>

namespace NotificationDrain {

constexpr int idleMs = 1000;
constexpr int retryMs = 125;
constexpr int maxMessages = 8;
constexpr auto timeBudget = std::chrono::milliseconds(4);

// The daemon exposes a FIFO with a non-waiting pop, not a queue length.
// Stop on empty/error and yield after a small burst. The budget cannot
// preempt a single RPC or a modal confirmation already in progress.
template<typename TakeOne, typename Clock = std::chrono::steady_clock>
int nextInterval(TakeOne takeOne, Clock = {})
{
    const auto begin = Clock::now();
    for (int i = 0; i < maxMessages; ++i) {
        if (!takeOne())
            return idleMs;
        if (Clock::now() - begin >= timeBudget)
            break;
    }
    return retryMs;
}

} // namespace NotificationDrain
#endif
