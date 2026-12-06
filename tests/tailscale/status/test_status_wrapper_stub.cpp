// Stub implementations of the Go FFI functions for test_status_json.cpp test
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

namespace
{

// Behaviour of the stubbed Go functions, adjustable from the tests via the stub_* functions below.
struct StubState {
    std::string statusJson = "{}";
    bool statusAccessDenied = false;
    std::string suggestedExitNode;
    bool daemonRunning = true;
};

// Function-local static instead of a namespace-scope variable: no mutable global, and no initialization order issues.
[[nodiscard]] StubState &state()
{
    static StubState instance;
    return instance;
}

// Allocates a copy of a string on the heap, the caller is responsible for calling std::free() on the result.
[[nodiscard]] char *mallocString(const std::string_view string)
{
    // NOLINTNEXTLINE(cppcoreguidelines-no-malloc)
    auto *buf = static_cast<char *>(std::malloc(string.size() + 1));
    if (buf != nullptr) {
        std::memcpy(buf, string.data(), string.size() + 1);
    }
    return buf;
}

} // namespace

extern "C" {

// Test controls, not part of the real wrapper API.
void stub_set_status_json(const char *json)
{
    state().statusJson = json;
}

void stub_set_status_access_denied(bool denied)
{
    state().statusAccessDenied = denied;
}

void stub_set_suggested_exit_node(const char *id)
{
    state().suggestedExitNode = id;
}

void stub_set_daemon_running(bool running)
{
    state().daemonRunning = running;
}

void stub_reset()
{
    state() = StubState{};
}

char *tailscale_status()
{
    return state().statusAccessDenied ? nullptr : mallocString(state().statusJson);
}

char *tailscale_suggest_exit_node()
{
    return mallocString(state().suggestedExitNode);
}

bool tailscale_daemon_running()
{
    return state().daemonRunning;
}

} // extern "C"
