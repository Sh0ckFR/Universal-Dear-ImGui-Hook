#include "internal.h"
#include "streamline.h"

#include <winternl.h>

#include <malloc.h>

#include <atomic>
#include <cwchar>
#include <vector>

#include "imgui_impl_win32.h"

namespace uih::detail {
namespace {

struct RendererSlot {
    const Renderer* renderer;
    bool attempted = false;
    bool installed = false;
};

HANDLE g_worker = nullptr;
HANDLE g_stopEvent = nullptr;
HANDLE g_wakeEvent = nullptr;
void* g_dllNotificationCookie = nullptr;
std::atomic<bool> g_unloadRequested{false};
// False when Stop() left a thread inside a hook: the module must stay loaded.
std::atomic<bool> g_hooksIdle{true};
// Held while this copy of the hook has hooks in the process: see Start().
HANDLE g_instance = nullptr;

RendererSlot g_renderers[] = {
    {&kVulkanRenderer},
    {&kOpenGLRenderer},
    {&kD3D9Renderer},
    {&kDxgiRenderer},
    {&kD3D12QueueRenderer},
    {&kDirectInputHooks},
    {&kXInput14Hooks},
    {&kXInput13Hooks},
    {&kXInput910Hooks},
    {&kClockHooks},
};

std::atomic<HWND> g_window{nullptr};

// Hooks of the overlay: the code that uses the library may place its own with MinHook.
std::vector<void*> g_hookTargets;
bool g_ownsMinHook = false;
// The code of those hooks, which the code patches of the assistant must leave alone.
struct HookCode {
    uintptr_t target;
    uintptr_t trampoline;
    uintptr_t detour;
};
std::mutex g_hookCodeMutex;
std::vector<HookCode> g_hookCode;

// ntdll DLL load notifications -------------------------------------------

constexpr ULONG kDllLoaded = 1;

struct LdrDllLoadedNotificationData {
    ULONG Flags;
    const UNICODE_STRING* FullDllName;
    const UNICODE_STRING* BaseDllName;
    void* DllBase;
    ULONG SizeOfImage;
};

using LdrDllNotificationFunction = void(CALLBACK*)(ULONG reason, const void* data, void* context);
using LdrRegisterDllNotificationFn = NTSTATUS(NTAPI*)(ULONG flags, LdrDllNotificationFunction fn, void* context, void** cookie);
using LdrUnregisterDllNotificationFn = NTSTATUS(NTAPI*)(void* cookie);

bool RendererWanted(const Renderer* renderer) {
    if (renderer == &kDxgiRenderer)
        return WantBackend(Backend::D3D10) || WantBackend(Backend::D3D11) || WantBackend(Backend::D3D12);
    if (renderer == &kD3D9Renderer)
        return WantBackend(Backend::D3D9);
    if (renderer == &kD3D12QueueRenderer)
        return WantBackend(Backend::D3D12);
    if (renderer == &kOpenGLRenderer)
        return WantBackend(Backend::OpenGL);
    if (renderer == &kVulkanRenderer)
        return WantBackend(Backend::Vulkan);
    return true;
}

bool IsWatchedModule(const UNICODE_STRING* name) {
    if (!name || !name->Buffer)
        return false;
    for (const RendererSlot& slot : g_renderers) {
        for (const wchar_t* module : slot.renderer->modules) {
            if (!module)
                break;
            size_t length = wcslen(module);
            if (name->Length == length * sizeof(wchar_t) && _wcsnicmp(name->Buffer, module, length) == 0)
                return true;
        }
    }
    return false;
}

bool ModuleLoaded(const Renderer* renderer) {
    for (const wchar_t* module : renderer->modules)
        if (module && GetModuleHandleW(module))
            return true;
    return false;
}

void CALLBACK OnDllNotification(ULONG reason, const void* data, void*) {
    if (reason != kDllLoaded)
        return;
    auto* loaded = static_cast<const LdrDllLoadedNotificationData*>(data);
    if (IsWatchedModule(loaded->BaseDllName))
        SetEvent(g_wakeEvent);
}

void InstallLoadedRenderers() {
    if (!streamline::WaitUntilReady(g_stopEvent))
        return;
    for (RendererSlot& slot : g_renderers) {
        if (slot.attempted || !RendererWanted(slot.renderer) || !ModuleLoaded(slot.renderer))
            continue;
        slot.attempted = true;
        slot.installed = slot.renderer->Install();
        Log("%s hooks %s", slot.renderer->name, slot.installed ? "installed" : "unavailable");
    }
}

DWORD WINAPI Worker(void*) {
    MH_STATUS status = MH_Initialize();
    if (status == MH_OK) {
        g_ownsMinHook = true;
    } else if (status != MH_ERROR_ALREADY_INITIALIZED) {
        Log("MH_Initialize failed: %s", MH_StatusToString(status));
        return 1;
    }

    input::InstallHooks();
    clocks::InstallHooks();

    // Registered before the first pass: a module loaded meanwhile wakes the loop below.
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto registerFn = GetProc<LdrRegisterDllNotificationFn>(ntdll, "LdrRegisterDllNotification");
    auto unregisterFn = GetProc<LdrUnregisterDllNotificationFn>(ntdll, "LdrUnregisterDllNotification");
    if (registerFn && unregisterFn && registerFn(0, OnDllNotification, nullptr, &g_dllNotificationCookie) != 0)
        g_dllNotificationCookie = nullptr;

    InstallLoadedRenderers();

    HANDLE events[] = {g_stopEvent, g_wakeEvent};
    while (WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1)
        InstallLoadedRenderers();

    if (g_dllNotificationCookie) {
        unregisterFn(g_dllNotificationCookie);
        g_dllNotificationCookie = nullptr;
    }
    return 0;
}

DWORD WINAPI UnloadThread(void* module) {
    uih::Stop();
    if (!g_hooksIdle) {
        Log("A thread is still inside a hook, the library stays loaded");
        return 0;
    }
    // Every hook left leads into the module.
    MH_Uninitialize();
    FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
}

DWORD WINAPI RemoveThread(void*) {
    StopUntilMenuInput();
    return 0;
}

void DisableHooks() {
    for (void* target : g_hookTargets)
        MH_QueueDisableHook(target);
    MH_ApplyQueued();
}

// Once no thread runs the hooks: MinHook frees the trampolines they call
// the application through, and Uninstall() clears the pointers to them.
void RemoveHooks(bool uninitialize) {
    Sleep(100);
    for (void* target : g_hookTargets)
        MH_RemoveHook(target);
    g_hookTargets.clear();
    {
        std::lock_guard<std::mutex> lock(g_hookCodeMutex);
        g_hookCode.clear();
    }
    if (uninitialize && g_ownsMinHook) {
        MH_Uninitialize();
        g_ownsMinHook = false;
    }
    input::UninstallHooks();
    clocks::UninstallHooks();
    for (RendererSlot& slot : g_renderers)
        if (slot.attempted)
            slot.renderer->Uninstall();
}

void TeardownRenderers() {
    for (RendererSlot& slot : g_renderers)
        if (slot.installed)
            Guarded([&] { slot.renderer->Teardown(); });
}

bool ApplicationFocused() {
    DWORD process = 0;
    HWND foreground = GetForegroundWindow();
    return foreground && GetWindowThreadProcessId(foreground, &process) && process == GetCurrentProcessId();
}

// The first XInput controller, read directly: the hooks are removed.
WORD ControllerButtons() {
    using XInputGetStateFn = DWORD(WINAPI*)(DWORD, void*);
    static const auto getState = [] {
        HMODULE xinput = LoadLibraryW(L"xinput1_4.dll");
        return xinput ? GetProc<XInputGetStateFn>(xinput, "XInputGetState") : nullptr;
    }();
    // XINPUT_STATE: packet number, then the buttons.
    struct {
        DWORD packet;
        WORD buttons;
        BYTE rest[10];
    } state{};
    return getState && getState(0, &state) == ERROR_SUCCESS ? state.buttons : 0;
}

} // namespace

bool CreateHook(const char* name, void* target, void* detour, void** original) {
    MH_STATUS status = MH_CreateHook(target, detour, original);
    if (status == MH_OK) {
        g_hookTargets.push_back(target);
        {
            std::lock_guard<std::mutex> lock(g_hookCodeMutex);
            g_hookCode.push_back({reinterpret_cast<uintptr_t>(target), reinterpret_cast<uintptr_t>(original ? *original : nullptr),
                                  reinterpret_cast<uintptr_t>(detour)});
        }
        status = MH_EnableHook(target);
    }
    if (status != MH_OK) {
        Log("Hooking %s at %p failed: %s", name, target, MH_StatusToString(status));
        return false;
    }
    Log("Hooked %s at %p", name, target);
    return true;
}

bool OverlapsOwnHook(uintptr_t address, size_t size) {
    auto overlaps = [&](uintptr_t start, size_t length) { return start && address < start + length && start < address + size; };
    std::lock_guard<std::mutex> lock(g_hookCodeMutex);
    for (const HookCode& hook : g_hookCode) {
        // The jump MinHook writes, and the one before the function of a hot-patch hook.
        // The trampolines share blocks of a page, and the detours are the library's.
        if (overlaps(hook.target - 5, 13) || overlaps(hook.trampoline & ~uintptr_t{0xfff}, 0x1000) || overlaps(hook.detour, 16))
            return true;
    }
    return false;
}

bool BindWindow(HWND window) {
    if (!window || !IsWindow(window)) {
        Log("Cannot bind to invalid window %p", window);
        return false;
    }
    if (g_window == window && ImGui::GetCurrentContext())
        return true;

    InputLock lock;
    if (!CreateContext()) {
        input::Detach();
        ImGui_ImplWin32_Shutdown();
    }

    g_window = window;
    ImGui_ImplWin32_Init(window);
    input::Attach(window);
    Log("Bound to window %p", window);
    return true;
}

NativeWindow BoundWindow() { return g_window; }

void UnbindWindow() {
    InputLock lock;
    if (!ImGui::GetCurrentContext())
        return;
    input::Detach();
    ImGui_ImplWin32_Shutdown();
    DestroyContext();
    g_window = nullptr;
}

namespace platform {

void WriteLog(const char* line) { OutputDebugStringA(line); }

bool Start() {
    // One copy of the hook per process. A second one, such as another DLL
    // built from this library, would hook the same functions over the first
    // one's hooks, and jump into its freed code once the first one unloads.
    if (!g_instance) {
        wchar_t name[64];
        swprintf(name, 64, L"Local\\Universal-ImGui-Hook-%lu", GetCurrentProcessId());
        HANDLE instance = CreateMutexW(nullptr, FALSE, name);
        if (instance && GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(instance);
            Log("Another copy of the hook runs in this process: unload it first, this one does not start");
            return false;
        }
        g_instance = instance;
    }
    if (!g_hooksIdle) {
        if (!WaitForIdleHooks(0)) {
            Log("A thread is still inside a hook, the hook cannot start yet");
            return false;
        }
        RemoveHooks(false);
        g_hooksIdle = true;
    }
    g_unloadRequested = false;
    for (RendererSlot& slot : g_renderers)
        slot.attempted = slot.installed = false;

    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_worker = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    if (!g_worker) {
        Log("CreateThread failed: %lu", GetLastError());
        return false;
    }
    return true;
}

void Stop() {
    SetEvent(g_stopEvent);
    WaitForSingleObject(g_worker, INFINITE);
    CloseHandle(g_worker);
    g_worker = nullptr;

    // Release GPU resources on the thread that renders. Fall back to this
    // thread when the application stopped presenting, but not while a frame
    // of the overlay still uses them: that thread releases them afterwards.
    if (!TeardownOnRenderThread(1000)) {
        Log("Rendering thread did not respond, releasing resources from Stop()");
        if (!ReleaseOverlayWithin(2000, TeardownRenderers))
            Log("The overlay is still drawing, it is released when the frame ends");
    }

    DisableHooks();
    g_hooksIdle = WaitForIdleHooks(2000);
    if (g_hooksIdle)
        RemoveHooks(!StoppingToResume());
    else
        Log("A thread is still inside a hook, the hooks are removed on the next start");

    CloseHandle(g_stopEvent);
    CloseHandle(g_wakeEvent);
    g_stopEvent = g_wakeEvent = nullptr;
    // Hooks left in place, or kept to resume, keep the process to this copy.
    if (g_hooksIdle && !StoppingToResume() && g_instance) {
        CloseHandle(g_instance);
        g_instance = nullptr;
    }
}

void NewFrame() {
    input::OwnCalls own;
    ImGui_ImplWin32_NewFrame();
}

bool IsKeyDown(int key) { return (input::RealAsyncKeyState(key) & 0x8000) != 0; }

float WindowScale() {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    static auto getDpiForWindow = GetProc<GetDpiForWindowFn>(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    UINT dpi = getDpiForWindow && g_window ? getDpiForWindow(g_window) : 0;
    return dpi ? static_cast<float>(dpi) / USER_DEFAULT_SCREEN_DPI : 1.0f;
}

float SdrWhiteNits() {
    // DISPLAYCONFIG_SDR_WHITE_LEVEL, missing from older SDKs: 1000 is 80 nits.
    struct SdrWhiteLevel {
        DISPLAYCONFIG_DEVICE_INFO_HEADER header;
        ULONG level;
    };
    constexpr auto kGetSdrWhiteLevel = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(11);
    // Read again every 2 seconds, since the player may change it in the display settings.
    static ULONGLONG checked = 0;
    static float nits = 80.0f;
    ULONGLONG now = GetTickCount64();
    if (checked && now - checked < 2000)
        return nits;
    checked = now;
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    UINT32 pathCount = 0;
    UINT32 modeCount = 0;
    if (!GetMonitorInfoW(MonitorFromWindow(g_window, MONITOR_DEFAULTTOPRIMARY), &monitor) ||
        GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS)
        return nits;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS)
        return nits;
    for (UINT32 i = 0; i < pathCount; ++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source), paths[i].sourceInfo.adapterId, paths[i].sourceInfo.id};
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || wcscmp(source.viewGdiDeviceName, monitor.szDevice) != 0)
            continue;
        SdrWhiteLevel white{};
        white.header = {kGetSdrWhiteLevel, sizeof(white), paths[i].targetInfo.adapterId, paths[i].targetInfo.id};
        if (DisplayConfigGetDeviceInfo(&white.header) == ERROR_SUCCESS && white.level)
            nits = white.level * 80.0f / 1000.0f;
        break;
    }
    return nits;
}

bool IsFocused() {
    HWND foreground = GetForegroundWindow();
    return foreground && (foreground == g_window || IsChild(g_window, foreground));
}

// Without a module to free, as when the DLL stands in for dinput8.dll, the
// overlay is removed and comes back with the menu input.
void Unload() {
    if (g_unloadRequested.exchange(true))
        return;
    HMODULE module = GetConfig().module;
    Log("%s requested", module ? "Unload" : "Removal");
    HANDLE thread = CreateThread(nullptr, 0, module ? UnloadThread : RemoveThread, module, 0, nullptr);
    if (thread)
        CloseHandle(thread);
}

bool TeardownBackends() {
    TeardownRenderers();
    return true;
}

bool HasFocus(HWND window) {
    HWND foreground = GetForegroundWindow();
    return window && foreground && (foreground == window || foreground == GetAncestor(window, GA_ROOT));
}

bool RunGuarded(void (*work)(void*), void* context) {
#ifdef _MSC_VER
    DWORD code = 0;
    __try {
        work(context);
        return true;
    } __except (code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
    }
    if (code == EXCEPTION_STACK_OVERFLOW)
        _resetstkoflw();
    OnFault(code);
    return false;
#else
    // MinGW-w64 has no structured exception handling: C++ exceptions only.
    try {
        work(context);
        return true;
    } catch (...) {
        OnFault(0xE06D7363);
        return false;
    }
#endif
}

bool MenuInputDown(const Config& config) {
    if (!ApplicationFocused())
        return false;
    if (config.menuKey && (GetAsyncKeyState(config.menuKey) & 0x8000))
        return true;
    return config.menuButtons && (ControllerButtons() & config.menuButtons) == config.menuButtons;
}

} // namespace platform

} // namespace uih::detail
