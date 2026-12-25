#ifndef KTAILCTL_ONLINE_TRACKER_HPP
#define KTAILCTL_ONLINE_TRACKER_HPP

#include <cstdint>
#include <optional>
#include <utility>

#include "status.hpp"

// Turns a stream of (backend state, daemon running) observations into "went online" / "went offline" changes.
class OnlineTracker
{
public:
    enum class Change : uint8_t {
        None,
        WentOnline,
        WentOffline
    };

    [[nodiscard]] static auto isOnline(Status::BackendState state, bool daemonRunning) noexcept -> bool
    {
        return daemonRunning && state == Status::BackendState::Running;
    }

    auto update(Status::BackendState state, bool daemonRunning) noexcept -> Change
    {
        using enum Change;
        if (daemonRunning && state == Status::BackendState::NoState) {
            return None;
        }
        const bool online = isOnline(state, daemonRunning);
        if (const std::optional<bool> previous = std::exchange(mOnline, online); !previous.has_value() || (*previous == online)) {
            return None;
        }
        return online ? WentOnline : WentOffline;
    }

private:
    std::optional<bool> mOnline;
};

#endif // KTAILCTL_ONLINE_TRACKER_HPP
