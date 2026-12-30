// Declarations shared by the Windows and the Linux test hosts.
#pragma once

#ifdef _WIN32
#include <windows.h>
#else
#include <X11/Xlib.h>
#endif

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

constexpr int kSkip = 77;
constexpr float kClear[4] = {0.1f, 0.2f, 0.3f, 1.0f};
// The color the host clears to while g_flashClear is set, for the wait
// command of the remote control, which waits for the screen to change.
constexpr float kFlashClear[4] = {0.9f, 0.6f, 0.1f, 1.0f};
inline std::atomic<bool> g_flashClear{false};
inline const float* ClearColor() { return g_flashClear ? kFlashClear : kClear; }
constexpr int kWidth = 800;
constexpr int kHeight = 600;

#ifdef _WIN32
using HostWindow = HWND;
#else
struct HostWindow {
    Display* display;
    Window window;
    // A native Wayland surface instead (tests/host_wayland.cpp): wl_display and wl_surface.
    void* wlDisplay = nullptr;
    void* wlSurface = nullptr;
};
#endif

struct Options {
    std::string api;
    std::string dll;
    std::string proxy;
    // Library shown with its menu open until the window is closed.
    std::string preview;
    int injectAt = 30;
    // Hotkeys the library was built with, 0 for INSERT and F11.
    int menuKey = 0;
    int unloadKey = 0;
    float scale = 0.0f;
    // Delay before the swap chain is created, so hooks started earlier are in place.
    int settleMs = 0;
    bool warp = false;
    bool capture = false;
    bool deviceProcAddr = false;
    bool decoyQueue = false;
    // "srgb" or "float": a back buffer that stores linear values. "hdr10"
    // (D3D12): a 10-bit swap chain set to the PQ color space.
    std::string format;
    // With --format hdr10: once the overlay showed, the hook stops, the host
    // turns HDR off, and the hook starts again.
    bool hdrOff = false;
    // "raw" or "directinput" on Windows, "x11" or "wayland" on Linux: checks
    // the input the host reads while the menu is open.
    std::string input;
    // Fake xinput1_4.dll driving the controller scenario.
    std::string gamepad;
    // Fake sl.interposer.dll of tests/fake_streamline.cpp, for the startup of games with DLSS.
    std::string streamline;
    // Fake Unity runtime of tests/fake_unity.cpp, for the engine commands of the remote control.
    std::string engine;
    // A real Mono runtime and the assembly of tests/mono/Game.cs, with the
    // directory holding its lib and etc directories when it does not know them.
    std::string mono;
    std::string monoAssembly;
    std::string monoRoot;
    // The objects of an Unreal Engine game in the host: 4 or 5, tests/fake_unreal.h.
    int unreal = 0;
    // Where the remote test copies the C++ SDK it dumped of every package.
    std::string dumpSdk;
    // A library built against that SDK, tests/sdk: its test runs against the fake game.
    std::string sdkTest;
    bool egl = false;
    bool lookup = false;
    // Changes the size of the window and of the back buffers while the menu is open.
    bool resize = false;
    // Starts the overlay a second time after it was removed.
    bool reload = false;
    // Switches the display to kFullscreen and back while the menu is open.
    bool fullscreen = false;
    // Removes the overlay with the unload key and brings it back with the menu key.
    bool remove = false;
    // "before" or "after" the library starts: the host places a hook with MinHook.
    std::string ownHooks;
    // "access" or "exception": the render callback faults, as a bug in a menu would.
    std::string fault;
    // A second window with its own swap chain presents too.
    bool secondWindow = false;
    // The second window renders with the device of the first one.
    bool sharedDevice = false;
    // D3D11, D3D12: the swap chain is made for composition, without a window.
    bool composition = false;
    // Copies a frame with uih::CaptureFrame() while the menu is open.
    bool captureFrame = false;
    // Drives the remote control as remote/uih_mcp.py does, then stops the hook
    // while a client is connected.
    bool remote = false;
    // With remote: the memory commands too, on values of the host.
    bool remoteMemory = false;
    // With remote and remoteMemory: the advanced features, typing, mouse
    // moves and drags, wait, pointers, the watch list and the instruction watch.
    bool remoteAdvanced = false;
    // Images created with uih::CreateTexture() and drawn every frame.
    int textures = 0;
    // Removes the device of the host while the menu is open, then creates a
    // new one, as a game recovering from a GPU fault does.
    bool removeDevice = false;
    // The Vulkan host recreates its swap chain after VK_ERROR_OUT_OF_DATE_KHR
    // only, not after VK_SUBOPTIMAL_KHR, as many engines do.
    bool ignoreSuboptimal = false;
    // The Vulkan swap chain images are only written by transfers, as by
    // engines that copy their frame into them.
    bool transferOnly = false;
    // Linux: the EGL host presents with eglSwapBuffersWithDamage, which
    // applications look up by name, and redraws and reports a single pixel
    // once the buffer holds the rest of the window.
    bool swapWithDamage = false;
    // Linux: path the host opens the Vulkan loader from instead of
    // libvulkan.so.1, as applications that open libvulkan.so do.
    std::string vulkanLibrary;
    // The host renders on a thread of its own while the thread of the window
    // dispatches a flood of input messages, as engines with a render thread do.
    bool renderThread = false;
    // The host subclasses its window after the overlay did.
    bool resubclass = false;
    // Starts the hook through the C interface of include/uih_c.h (tests/c_api.c).
    bool cApi = false;
    // --bench N: the time of N frames, vsync off, without the overlay, with
    // its menu closed, with it open, and without it again after Stop().
    int benchFrames = 0;
    // Deletes the OpenGL context while the menu is open and renders with a
    // new one, as games do when the video settings change.
    bool recreateContext = false;
    // Once the overlay showed, the host destroys its context and renders
    // with this API in a new window, as games that draw their splash screen
    // with another API do.
    std::string switchApi;
    // A second window presents with this API on a thread of its own while the
    // first one presents with --api on another, and the focus moves the
    // overlay between them, as a game with a launcher or tool window does.
    std::string presentRace;
    // D3D12: the GPU runs each frame of the host this long after it was
    // submitted, as a busy GPU does, so the frames of the overlay are still in
    // flight when the next one starts. 0 without it.
    int gpuLatencyMs = 0;
    // Duration of a frame of the overlay that outlasts the wait of
    // uih::Stop() for the thread that presents, as a slow render callback or
    // a stalled GPU make it. 0 without it.
    int slowFrameMs = 0;
    // The OpenGL host leaves a framebuffer object and a pixel unpack buffer
    // of its own bound when it swaps buffers, as engines that render offscreen do.
    bool boundFramebuffer = false;
};

// Pixel of the probe drawn by tests/input_preload.cpp in the Linux input scenario.
constexpr int kInputProbe[2] = {350, 250};
// Center of the probe that tests/input_preload.cpp turns green once the menu got a left click on it.
constexpr int kClickProbe[2] = {550, 250};

// Display mode of the fullscreen scenario.
constexpr int kFullscreen[2] = {800, 600};

// Sizes the resize scenario goes through: larger, then smaller than the
// start, within the 1024x768 and 1280x720 screens of the CI runners.
constexpr int kResizes[][2] = {{960, 640}, {720, 560}};

struct Host {
    virtual ~Host() = default;
    virtual bool Init(HostWindow window, const Options& options) = 0;
    virtual void Frame() = 0;
    // A host on `window` that renders with the device of this one, as an
    // application with several windows does. Null when the API cannot.
    virtual std::unique_ptr<Host> ShareDevice(HostWindow, const Options&) { return nullptr; }
    // Resizes the back buffers to the new size of the window, as a game does
    // when the resolution changes. False when the host cannot.
    virtual bool Resize(int, int) { return false; }
    // Exclusive fullscreen at kFullscreen, or back to the window, through the
    // API. False when the API has no exclusive mode.
    virtual bool Fullscreen(bool) { return false; }
    // Makes the device removed, as a GPU fault does. False when the API cannot.
    virtual bool RemoveDevice() { return false; }
    // Deletes the context and makes a new one current, with textures of its
    // own. False when the API has no context.
    virtual bool RecreateContext() { return false; }
    // False when the textures of RecreateContext() were deleted or changed.
    virtual bool TexturesIntact() { return true; }
    // Sets the HDR10 swap chain to the default SDR color space, as a game
    // does when the player turns HDR off. False when the host cannot.
    virtual bool TurnHdrOff() { return false; }
    // Errors reported by the validation layers enabled for the test, 0 without them.
    virtual int ValidationErrors() const { return 0; }
};

inline void Settle(const Options& options) {
    std::this_thread::sleep_for(std::chrono::milliseconds(options.settleMs));
}

std::unique_ptr<Host> CreateVulkanHost();
