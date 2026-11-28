// The hook with the remote control on, preloaded by the remote scenario of
// host_linux.cpp, with the memory commands, the advanced features and the
// tools of remote_tools.h: served on the socket uih-host-<pid of the host>.
// With UIH_TEST_C_TOOLS=1, the tools are registered through the C interface
// (tests/c_api.c) instead. With UIH_TEST_GAME_THREAD=1, the tools of
// RegisterGameThreadTools() too.
#include <stdlib.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

#include "internal.h"
#include "uih.h"

#define UIH_TEST_TOOLS_HOOK
#define UIH_TEST_TOOLS_REGISTER_ONLY
#include "remote_tools.h"

extern "C" bool uih_test_register_c_tools(void (*ran)(void));

namespace {

long ThreadId() { return syscall(SYS_gettid); }

// The thread that runs the tools: the one that renders and reads the events of the host.
std::atomic<long> g_toolThread{0};
std::mutex g_queuedMutex;
// What the queued call answered, the thread it ran on; empty while it waits.
std::string g_queued;

// test_queue_call waits for an engine call on a thread of its own, as the
// Engine tab of the AI Advanced Features window does; test_queued_call says
// where it ran: pending, main (the thread of the tools), or another thread.
void RegisterGameThreadTools() {
    uih::RegisterTool("test_queue_call", "Waits on a thread of its own for a call on the game's main thread.", nullptr, [](const std::string&) {
        g_toolThread = ThreadId();
        {
            std::lock_guard<std::mutex> lock(g_queuedMutex);
            g_queued.clear();
        }
        std::thread([] {
            std::string ran = uih::detail::remote::RunOnGameThread([] { return std::to_string(ThreadId()); });
            std::lock_guard<std::mutex> lock(g_queuedMutex);
            g_queued = ran;
        }).detach();
        return std::string("queued");
    });
    uih::RegisterTool("test_queued_call", "Where the call of test_queue_call ran.", nullptr, [](const std::string&) {
        std::lock_guard<std::mutex> lock(g_queuedMutex);
        if (g_queued.empty())
            return std::string("pending");
        if (g_queued == std::to_string(g_toolThread.load()))
            return std::string("main");
        return g_queued.rfind("error", 0) == 0 ? g_queued : "thread " + g_queued;
    });
}

} // namespace

__attribute__((constructor)) static void Load() {
    std::string socket = "uih-host-" + std::to_string(getpid());
    uih::Config config;
    config.remoteControl = true;
    config.remoteMemory = true;
    config.aiAdvancedFeatures = true;
    config.remotePipe = socket.c_str();
    config.debugLog = true;
    const char* cTools = getenv("UIH_TEST_C_TOOLS");
    if (cTools && *cTools == '1')
        uih_test_register_c_tools([] {});
    else
        RegisterTestTools();
    const char* gameThread = getenv("UIH_TEST_GAME_THREAD");
    if (gameThread && *gameThread == '1')
        RegisterGameThreadTools();
    uih::Start(config);
}
