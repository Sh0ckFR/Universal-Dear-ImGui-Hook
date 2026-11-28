// OpenGL and Vulkan application driven with the hotkeys while the hook is preloaded.
#include "host.h"
#include "remote_memory.h"
#include "remote_advanced.h"
#include "remote_client.h"
#include "remote_time.h"
#include "remote_code.h"
#include "remote_tools.h"
#include "remote_engine.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glx.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>
#include <dlfcn.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifndef GL_APIENTRY
#define GL_APIENTRY
#endif

namespace {

// Position and size of the second window, beside the first one on the 1280x720 screen of the CI.
constexpr int kSecondWindow[4] = {820, 0, 400, 300};

struct OpenGLHost : Host {
    virtual VisualID ChooseVisual(Display* display) = 0;

    // Framebuffer object and pixel unpack buffer left bound by the
    // bound framebuffer scenario.
    GLuint framebuffer = 0;
    GLuint unpackBuffer = 0;
    void(GL_APIENTRY* bindFramebuffer)(GLenum, GLuint) = nullptr;
    void(GL_APIENTRY* bindBuffer)(GLenum, GLuint) = nullptr;

    template <typename Proc>
    bool CreateOffscreenTarget(Proc proc) {
        constexpr GLenum kFramebuffer = 0x8D40;
        constexpr GLenum kColorAttachment0 = 0x8CE0;
        constexpr GLenum kPixelUnpackBuffer = 0x88EC;
        constexpr GLenum kStreamDraw = 0x88E0;
        auto genFramebuffers = reinterpret_cast<void(GL_APIENTRY*)(GLsizei, GLuint*)>(proc("glGenFramebuffers"));
        auto framebufferTexture2D = reinterpret_cast<void(GL_APIENTRY*)(GLenum, GLenum, GLenum, GLuint, GLint)>(proc("glFramebufferTexture2D"));
        auto genBuffers = reinterpret_cast<void(GL_APIENTRY*)(GLsizei, GLuint*)>(proc("glGenBuffers"));
        auto bufferData = reinterpret_cast<void(GL_APIENTRY*)(GLenum, ptrdiff_t, const void*, GLenum)>(proc("glBufferData"));
        bindFramebuffer = reinterpret_cast<void(GL_APIENTRY*)(GLenum, GLuint)>(proc("glBindFramebuffer"));
        bindBuffer = reinterpret_cast<void(GL_APIENTRY*)(GLenum, GLuint)>(proc("glBindBuffer"));
        if (!genFramebuffers || !framebufferTexture2D || !genBuffers || !bufferData || !bindFramebuffer || !bindBuffer)
            return false;
        GLuint texture = 0;
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindTexture(GL_TEXTURE_2D, 0);
        genFramebuffers(1, &framebuffer);
        bindFramebuffer(kFramebuffer, framebuffer);
        framebufferTexture2D(kFramebuffer, kColorAttachment0, GL_TEXTURE_2D, texture, 0);
        bindFramebuffer(kFramebuffer, 0);
        genBuffers(1, &unpackBuffer);
        bindBuffer(kPixelUnpackBuffer, unpackBuffer);
        bufferData(kPixelUnpackBuffer, 16, nullptr, kStreamDraw);
        bindBuffer(kPixelUnpackBuffer, 0);
        return true;
    }

    // The window is cleared through the default framebuffer, then the
    // offscreen target is left bound for the swap.
    void BindForSwap(bool offscreen) {
        constexpr GLenum kFramebuffer = 0x8D40;
        constexpr GLenum kPixelUnpackBuffer = 0x88EC;
        if (!framebuffer)
            return;
        bindFramebuffer(kFramebuffer, offscreen ? framebuffer : 0);
        bindBuffer(kPixelUnpackBuffer, offscreen ? unpackBuffer : 0);
    }

    static bool IsVersion3() {
        const char* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
        return version && version[0] >= '3';
    }

    static void Clear() {
        glClearColor(ClearColor()[0], ClearColor()[1], ClearColor()[2], ClearColor()[3]);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    bool Resize(int width, int height) override {
        glViewport(0, 0, width, height);
        return true;
    }

    // Textures of the host, which the overlay must leave alone.
    std::vector<GLuint> textures;
    static constexpr uint32_t kTexel = 0xff996633;

    void CreateTextures() {
        textures.assign(8, 0);
        glGenTextures(static_cast<GLsizei>(textures.size()), textures.data());
        for (GLuint texture : textures) {
            glBindTexture(GL_TEXTURE_2D, texture);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &kTexel);
        }
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    bool TexturesIntact() override {
        bool intact = true;
        for (GLuint texture : textures) {
            if (!glIsTexture(texture)) {
                intact = false;
                continue;
            }
            // Another texture may have been created under the name of a deleted one.
            GLint width = 0;
            GLint height = 0;
            uint32_t texel = 0;
            glBindTexture(GL_TEXTURE_2D, texture);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
            if (width == 1 && height == 1)
                glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, &texel);
            intact = intact && texel == kTexel;
        }
        glBindTexture(GL_TEXTURE_2D, 0);
        return intact;
    }
};

// GLX --------------------------------------------------------------------

struct GlxHost : OpenGLHost {
    Display* display = nullptr;
    GLXFBConfig config = nullptr;
    GLXDrawable drawable = 0;
    GLXContext context = nullptr;
    void (*swapBuffers)(Display*, GLXDrawable) = glXSwapBuffers;

    VisualID ChooseVisual(Display* dpy) override {
        const int attributes[] = {GLX_RENDER_TYPE, GLX_RGBA_BIT, GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT, GLX_DOUBLEBUFFER, True,
                                  GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8, None};
        int count = 0;
        GLXFBConfig* configs = glXChooseFBConfig(dpy, DefaultScreen(dpy), attributes, &count);
        if (!configs || count == 0)
            return 0;
        config = configs[0];
        XFree(configs);
        XVisualInfo* visual = glXGetVisualFromFBConfig(dpy, config);
        VisualID id = visual ? visual->visualid : 0;
        XFree(visual);
        return id;
    }

    bool Init(HostWindow window, const Options& options) override {
        display = window.display;
        drawable = window.window;
        if (options.lookup) {
            // Like GLFW: a GLX window, and functions looked up by name.
            using GetProcAddressFn = void (*(*)(const GLubyte*))();
            void* library = dlopen("libGL.so.1", RTLD_NOW | RTLD_GLOBAL);
            auto getProcAddress = library ? reinterpret_cast<GetProcAddressFn>(dlsym(library, "glXGetProcAddressARB")) : nullptr;
            if (!getProcAddress)
                return false;
            swapBuffers = reinterpret_cast<void (*)(Display*, GLXDrawable)>(getProcAddress(reinterpret_cast<const GLubyte*>("glXSwapBuffers")));
            drawable = glXCreateWindow(display, config, window.window, nullptr);
        }
        context = glXCreateNewContext(display, config, GLX_RGBA_TYPE, nullptr, True);
        if (!swapBuffers || !context || !glXMakeCurrent(display, drawable, context) || !IsVersion3())
            return false;
        return !options.boundFramebuffer ||
               CreateOffscreenTarget([](const char* name) { return reinterpret_cast<void*>(glXGetProcAddressARB(reinterpret_cast<const GLubyte*>(name))); });
    }

    void Frame() override {
        // Another host may have made its context current.
        glXMakeCurrent(display, drawable, context);
        BindForSwap(false);
        Clear();
        BindForSwap(true);
        swapBuffers(display, drawable);
    }

    bool RecreateContext() override {
        glXMakeCurrent(display, None, nullptr);
        glXDestroyContext(display, context);
        context = glXCreateNewContext(display, config, GLX_RGBA_TYPE, nullptr, True);
        if (!context || !glXMakeCurrent(display, drawable, context))
            return false;
        CreateTextures();
        return true;
    }
};

// EGL --------------------------------------------------------------------

struct EglHost : OpenGLHost {
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLConfig config = nullptr;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    EGLBoolean (*swapBuffers)(EGLDisplay, EGLSurface) = eglSwapBuffers;
    EGLBoolean (*swapBuffersWithDamage)(EGLDisplay, EGLSurface, const EGLint*, EGLint) = nullptr;
    bool bufferAge = false;
    int frame = 0;
    static constexpr EGLint kContextAttributes[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3, EGL_NONE};

    VisualID ChooseVisual(Display* dpy) override {
        display = eglGetDisplay(dpy);
        if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr) || !eglBindAPI(EGL_OPENGL_API))
            return 0;
        const EGLint attributes[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
                                     EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
        EGLint count = 0;
        EGLint visual = 0;
        if (!eglChooseConfig(display, attributes, &config, 1, &count) || count == 0)
            return 0;
        eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &visual);
        return static_cast<VisualID>(visual);
    }

    bool Init(HostWindow window, const Options& options) override {
        if (options.lookup) {
            // Like SDL: functions looked up by name.
            void* library = dlopen("libEGL.so.1", RTLD_NOW);
            swapBuffers = library ? reinterpret_cast<EGLBoolean (*)(EGLDisplay, EGLSurface)>(dlsym(library, "eglSwapBuffers")) : nullptr;
        }
        if (options.swapWithDamage) {
            const char* extensions = eglQueryString(display, EGL_EXTENSIONS);
            for (const char* name : {"EGL_KHR_swap_buffers_with_damage", "EGL_EXT_swap_buffers_with_damage"}) {
                if (extensions && strstr(extensions, name)) {
                    const char* function = name[4] == 'K' ? "eglSwapBuffersWithDamageKHR" : "eglSwapBuffersWithDamageEXT";
                    swapBuffersWithDamage = reinterpret_cast<EGLBoolean (*)(EGLDisplay, EGLSurface, const EGLint*, EGLint)>(eglGetProcAddress(function));
                    break;
                }
            }
            if (!swapBuffersWithDamage)
                return false;
            bufferAge = extensions && strstr(extensions, "EGL_EXT_buffer_age");
        }
        surface = eglCreateWindowSurface(display, config, window.window, nullptr);
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, kContextAttributes);
        if (!swapBuffers || surface == EGL_NO_SURFACE || context == EGL_NO_CONTEXT || !eglMakeCurrent(display, surface, surface, context) ||
            !IsVersion3())
            return false;
        return !options.boundFramebuffer || CreateOffscreenTarget([](const char* name) { return reinterpret_cast<void*>(eglGetProcAddress(name)); });
    }

    void Frame() override {
        eglMakeCurrent(display, surface, surface, context);
        if (!swapBuffersWithDamage) {
            BindForSwap(false);
            Clear();
            BindForSwap(true);
            swapBuffers(display, surface);
            return;
        }
        // As an application that only redraws and posts what changed: one
        // pixel in a corner, once the buffer holds the rest of the window.
        EGLint age = 0;
        if (bufferAge)
            eglQuerySurface(display, surface, EGL_BUFFER_AGE_EXT, &age);
        bool whole = bufferAge ? age == 0 : ++frame <= 10;
        const EGLint corner[4] = {0, 0, 1, 1};
        if (!whole) {
            glEnable(GL_SCISSOR_TEST);
            glScissor(corner[0], corner[1], corner[2], corner[3]);
        }
        Clear();
        glDisable(GL_SCISSOR_TEST);
        swapBuffersWithDamage(display, surface, corner, whole ? 0 : 1);
    }

    bool RecreateContext() override {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(display, context);
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, kContextAttributes);
        if (context == EGL_NO_CONTEXT || !eglMakeCurrent(display, surface, surface, context))
            return false;
        CreateTextures();
        return true;
    }
};

// Driver -----------------------------------------------------------------

int Fail(const char* message) {
    printf("FAIL: %s\n", message);
    return 1;
}

int Skip(const char* message) {
    printf("SKIP: %s\n", message);
    return kSkip;
}

// dlsym(RTLD_NEXT) from here has to find the hook, not what follows it.
bool CallerSeenThroughHook() {
    Dl_info info{};
    void* next = dlsym(RTLD_NEXT, "glXSwapBuffers");
    return next && dladdr(next, &info) && info.dli_fname && !strstr(info.dli_fname, "libGL");
}

Window CreateHostWindow(Display* display, VisualID visualId, int x = 0, int y = 0, int width = kWidth, int height = kHeight) {
    XVisualInfo wanted{};
    wanted.visualid = visualId;
    int count = 0;
    XVisualInfo* visual = XGetVisualInfo(display, VisualIDMask, &wanted, &count);
    if (!visual || count == 0)
        return 0;
    Window root = DefaultRootWindow(display);
    XSetWindowAttributes attributes{};
    attributes.colormap = XCreateColormap(display, root, visual->visual, AllocNone);
    attributes.event_mask = StructureNotifyMask;
    Window window = XCreateWindow(display, root, x, y, width, height, 0, visual->depth, InputOutput, visual->visual,
                                  CWColormap | CWBorderPixel | CWEventMask, &attributes);
    XFree(visual);

    long pid = getpid();
    XChangeProperty(display, window, XInternAtom(display, "_NET_WM_PID", False), XA_CARDINAL, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(&pid), 1);
    XStoreName(display, window, "uih host");
    XMapWindow(display, window);
    for (XEvent event{}; event.type != MapNotify;)
        XNextEvent(display, &event);
    XSetInputFocus(display, window, RevertToParent, CurrentTime);
    XSync(display, False);
    return window;
}

void PumpEvents(Display* display) {
    while (XPending(display)) {
        XEvent event;
        XNextEvent(display, &event);
    }
}

void HoldKey(Display* display, KeySym key, bool down) {
    XTestFakeKeyEvent(display, XKeysymToKeycode(display, key), down ? True : False, CurrentTime);
    XFlush(display);
}

// Real key presses: only sent while the host window has the focus.
bool PressKey(Display* display, Window window, KeySym key) {
    Window focus = 0;
    int revert = 0;
    XGetInputFocus(display, &focus, &revert);
    if (focus != window)
        return false;
    HoldKey(display, key, true);
    return true;
}

int CountOverlayPixels(Display* display, Window window) {
    XWindowAttributes attributes{};
    XGetWindowAttributes(display, window, &attributes);
    int width = attributes.width < kWidth ? attributes.width : kWidth;
    int height = attributes.height < kHeight ? attributes.height : kHeight;
    XImage* image = XGetImage(display, window, 0, 0, width, height, AllPlanes, ZPixmap);
    if (!image)
        return 0;
    int count = 0;
    for (int y = 0; y < image->height; ++y) {
        for (int x = 0; x < image->width; ++x) {
            unsigned long pixel = XGetPixel(image, x, y);
            int red = (pixel >> 16) & 0xff;
            int green = (pixel >> 8) & 0xff;
            int blue = pixel & 0xff;
            if (abs(red - 26) > 12 || abs(green - 51) > 12 || abs(blue - 77) > 12)
                ++count;
        }
    }
    XDestroyImage(image);
    return count;
}

// INSERT opens the menu, F11 removes the overlay, unless the library was built with other keys.
int Run(Display* display, Window window, Host& host, const std::string& name, const Options& options) {
    const KeySym menuKey = options.menuKey ? options.menuKey : XK_Insert;
    const KeySym unloadKey = options.unloadKey ? options.unloadKey : XK_F11;
    const int visible = kWidth * kHeight / 100;
    for (int frame = 0;; ++frame) {
        PumpEvents(display);
        if (frame == 90 && !PressKey(display, window, menuKey))
            return Skip("the host window does not have the focus");
        if (frame == 95)
            HoldKey(display, menuKey, false);
        if (frame == 180) {
            int pixels = CountOverlayPixels(display, window);
            printf("%d overlay pixels captured\n", pixels);
            if (pixels < visible)
                return Fail("overlay is not visible on screen");
            for (const auto& size : kResizes) {
                if (!options.resize)
                    break;
                XResizeWindow(display, window, size[0], size[1]);
                XSync(display, False);
                if (!host.Resize(size[0], size[1]))
                    return Fail("the host could not resize its back buffers");
                for (int i = 0; i < 30; ++i) {
                    PumpEvents(display);
                    host.Frame();
                    usleep(5000);
                }
                pixels = CountOverlayPixels(display, window);
                printf("resized to %dx%d: %d overlay pixels\n", size[0], size[1], pixels);
                if (pixels < visible)
                    return Fail("overlay is not visible after the resize");
            }
            if (options.recreateContext) {
                if (!host.RecreateContext())
                    return Fail("the host could not create a new context");
                // Beyond the frames the overlay waits before it follows another context.
                for (int i = 0; i < 120; ++i) {
                    PumpEvents(display);
                    host.Frame();
                    usleep(5000);
                }
                pixels = CountOverlayPixels(display, window);
                printf("new context: %d overlay pixels\n", pixels);
                if (pixels < visible)
                    return Fail("the overlay did not come back in the new context");
                if (!host.TexturesIntact())
                    return Fail("the overlay deleted or changed textures of the new context");
            }
            if (!PressKey(display, window, unloadKey))
                return Skip("the host window lost the focus");
        }
        if (frame == 185)
            HoldKey(display, unloadKey, false);
        if (frame == 400) {
            int pixels = CountOverlayPixels(display, window);
            printf("%d overlay pixels left after the unload key\n", pixels);
            if (pixels >= visible)
                return Fail("overlay is still visible after the unload key");
            if (!options.reload) {
                if (host.ValidationErrors() > 0)
                    return Fail("the validation layer reported errors");
                printf("PASS: %s\n", name.c_str());
                return 0;
            }
        }
        // The preloaded library stays: the menu key brings the overlay back.
        if (options.reload && frame == 420 && !PressKey(display, window, menuKey))
            return Skip("the host window lost the focus");
        if (options.reload && frame == 435)
            HoldKey(display, menuKey, false);
        if (options.reload && frame == 520) {
            int pixels = CountOverlayPixels(display, window);
            printf("%d overlay pixels after the menu key\n", pixels);
            if (pixels < visible)
                return Fail("the menu key did not bring the overlay back");
            if (!PressKey(display, window, unloadKey))
                return Skip("the host window lost the focus");
        }
        if (options.reload && frame == 535)
            HoldKey(display, unloadKey, false);
        if (options.reload && frame == 700) {
            int pixels = CountOverlayPixels(display, window);
            printf("%d overlay pixels after the second unload\n", pixels);
            if (pixels >= visible)
                return Fail("overlay is still visible after the second unload");
            if (host.ValidationErrors() > 0)
                return Fail("the validation layer reported errors");
            printf("PASS: %s, removed and brought back\n", name.c_str());
            return 0;
        }
        host.Frame();
        usleep(5000);
    }
}

// A second window, with its own context or device, presents after the first
// one every frame. The overlay stays on one window, follows the focus, and
// goes back to the first window when the second one stops presenting.
int RunSecondWindow(Display* display, Window window, Host& host, Window second, Host& secondHost, const std::string& name) {
    const int visible = kWidth * kHeight / 100;
    const int secondVisible = kSecondWindow[2] * kSecondWindow[3] / 100;
    bool presentSecond = true;
    auto run = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) {
            PumpEvents(display);
            host.Frame();
            if (presentSecond)
                secondHost.Frame();
            usleep(5000);
        }
    };
    auto onFirst = [&] { return CountOverlayPixels(display, window) >= visible && CountOverlayPixels(display, second) < secondVisible; };
    auto onSecond = [&] { return CountOverlayPixels(display, second) >= secondVisible && CountOverlayPixels(display, window) < visible; };
    auto waitFor = [&](auto condition) {
        for (int attempt = 0; attempt < 50 && !condition(); ++attempt)
            run(20);
        return condition();
    };
    auto focus = [&](Window target) {
        XSetInputFocus(display, target, RevertToParent, CurrentTime);
        XSync(display, False);
    };

    focus(window);
    run(90);
    if (!PressKey(display, window, XK_Insert))
        return Skip("the host window does not have the focus");
    run(5);
    HoldKey(display, XK_Insert, false);
    if (!waitFor(onFirst))
        return Fail("the overlay is not on the focused window only");
    run(60);
    if (!onFirst())
        return Fail("the overlay does not stay on the focused window");
    focus(second);
    if (!waitFor(onSecond))
        return Fail("the overlay did not follow the focus to the second window");
    run(60);
    if (!onSecond())
        return Fail("the overlay does not stay on the second window");
    presentSecond = false;
    if (!waitFor([&] { return CountOverlayPixels(display, window) >= visible; }))
        return Fail("the overlay did not go back when the second window stopped presenting");
    if (host.ValidationErrors() > 0 || secondHost.ValidationErrors() > 0)
        return Fail("the validation layer reported errors");
    printf("PASS: %s with a second window\n", name.c_str());
    return 0;
}

// The commands of remote/uih_mcp.py: the screenshot shows the game without
// the message of the assistant, which the overlay draws, and the keys reach
// the window through XTEST when it has the focus, as events otherwise.
// clock_gettime() from the host, as the game's code calls it.
int64_t GameMs() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<int64_t>(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}

// The fake Unity runtime, and the thread that reads the X events of the host.
FakeEngine g_engine;
bool g_engineLoaded = false;
uint64_t g_engineThread = 0;
RealMono g_mono;
bool g_monoLoaded = false;
FakeUnreal g_unreal;
std::string g_sdkCopy;
// A function of the preloaded library. dlsym(RTLD_DEFAULT) would find the
// stub in the procedure linkage table of an executable built without PIE.
void* PreloadedFunction(const char* name) {
    std::string preload = getenv("LD_PRELOAD") ? getenv("LD_PRELOAD") : "";
    for (size_t start = 0; start < preload.size();) {
        size_t end = preload.find_first_of(": ", start);
        if (end == std::string::npos)
            end = preload.size();
        std::string path = preload.substr(start, end - start);
        start = end + 1;
        if (path.find("uih_remote_preload") == std::string::npos)
            continue;
        void* library = dlopen(path.c_str(), RTLD_LAZY | RTLD_NOLOAD);
        void* function = library ? dlsym(library, name) : nullptr;
        if (library)
            dlclose(library);
        return function;
    }
    return nullptr;
}

// The test of tests/sdk, a library built against the SDK of the fake game,
// on a thread of its own while the window renders. On Linux the SDK has no
// GameThread: the library calls the functions from its thread.
int RunSdkTest(Display* display, Window window, Host& host, const std::string& path) {
    // Not built when the test that dumps its SDK was skipped, such as without Vulkan.
    if (access(path.c_str(), F_OK) != 0)
        return Skip("the library of the SDK was not built: the test that dumps the SDK did not run");
    XSelectInput(display, window, StructureNotifyMask);
    auto frame = [&] {
        while (XPending(display)) {
            XEvent event;
            XNextEvent(display, &event);
        }
        host.Frame();
        usleep(5000);
    };
    std::string report;
    int failed = -1;
    WhileRendering(
        [&] {
            void* library = dlopen(path.c_str(), RTLD_NOW);
            auto test = library ? reinterpret_cast<int (*)(char*, int)>(dlsym(library, "uih_sdk_test")) : nullptr;
            if (!test) {
                report = std::string("the library or its uih_sdk_test() did not load: ") + (library ? "" : dlerror());
                return;
            }
            std::vector<char> text(1 << 16);
            failed = test(text.data(), static_cast<int>(text.size()));
            report = text.data();
        },
        frame);
    printf("%s\n", report.c_str());
    if (failed != 0)
        return Fail("the program built against the SDK does not run against the game");
    return 0;
}

int RunRemote(Display* display, Window window, Host& host, const std::string& name) {
    int presses = 0;
    int releases = 0;
    // Right clicks at kClick.
    constexpr int kClick[2] = {120, 90};
    int clickPresses = 0;
    int clickReleases = 0;
    // Typed by the advanced commands, moves to kMove, and a drag with the
    // first button from kDragFrom to kDragTo.
    constexpr int kMove[2] = {150, 160};
    constexpr int kDragFrom[2] = {200, 200};
    constexpr int kDragTo[2] = {300, 250};
    std::string typed;
    int moves = 0;
    int dragPresses = 0;
    int dragMoves = 0;
    int dragReleases = 0;
    // While set, frames render without reading the events of the window.
    std::atomic<bool> holdEvents{false};
    std::atomic<int> frames{0};
    XSelectInput(display, window, StructureNotifyMask | KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask);
    auto frame = [&] {
        while (!holdEvents && XPending(display)) {
            XEvent event;
            XNextEvent(display, &event);
            if ((event.type == KeyPress || event.type == KeyRelease) && XLookupKeysym(&event.xkey, 0) == XK_u)
                ++(event.type == KeyPress ? presses : releases);
            if (event.type == KeyPress) {
                char text[8] = {};
                if (XLookupString(&event.xkey, text, sizeof(text) - 1, nullptr, nullptr) > 0)
                    typed += text;
            }
            if (event.type == MotionNotify && (event.xmotion.state & Button1Mask))
                ++dragMoves;
            else if (event.type == MotionNotify && event.xmotion.x == kMove[0] && event.xmotion.y == kMove[1])
                ++moves;
            if (event.type == ButtonPress && event.xbutton.button == Button1 && event.xbutton.x == kDragFrom[0] && event.xbutton.y == kDragFrom[1])
                ++dragPresses;
            if (event.type == ButtonRelease && event.xbutton.button == Button1 && event.xbutton.x == kDragTo[0] && event.xbutton.y == kDragTo[1])
                ++dragReleases;
            if ((event.type == ButtonPress || event.type == ButtonRelease) && event.xbutton.button == Button3 && event.xbutton.x == kClick[0] &&
                event.xbutton.y == kClick[1])
                ++(event.type == ButtonPress ? clickPresses : clickReleases);
            if (event.type == MappingNotify)
                XRefreshKeyboardMapping(&event.xmapping);
        }
        host.Frame();
        ++frames;
        usleep(5000);
    };
    for (int i = 0; i < 30; ++i)
        frame();
    int before = CountOverlayPixels(display, window);

    std::string info;
    std::string text;
    std::string screenshot;
    std::string unknownKey;
    std::string memoryFailure;
    std::string advancedFailure;
    std::string toolsFailure;
    std::string engineFailure;
    std::vector<uint8_t> rgb;
    WhileRendering(
        [&] {
            RemoteClient client;
            if (!client.Open())
                return;
            info = client.Request("info");
            screenshot = client.Request("screenshot 400");
            if (screenshot == "ok 400 300") {
                rgb.resize(400 * 300 * 3);
                if (!client.Read(rgb.data(), rgb.size()))
                    rgb.clear();
            }
            unknownKey = client.Request("key nokey 50");
            memoryFailure = CheckRemoteMemory(client);
            advancedFailure = CheckRemoteAdvanced(client);
            if (advancedFailure.empty())
                advancedFailure = CheckRemoteTime(client, GameMs);
            // The preloaded library stands for glXSwapBuffers().
            if (advancedFailure.empty())
                advancedFailure = CheckRemoteCode(client, PreloadedFunction("glXSwapBuffers"), "glXSwapBuffers", "this is the code of the overlay itself");
            toolsFailure = CheckRemoteTools(client);
            if (g_engineLoaded)
                engineFailure = CheckRemoteEngine(client, g_engine, true, g_engineThread);
            else if (g_monoLoaded)
                engineFailure = CheckRealMono(client, g_mono, true);
            else if (g_unreal.generation)
                engineFailure = CheckRemoteUnreal(client, g_unreal, true, g_sdkCopy);
            else if (client.Request("engine info") != "ok none")
                engineFailure = "engine info answers without a Unity runtime";
            // Last: chat say replaces the message with one of a few seconds.
            text = client.Request("text 60 hello\\nworld");
        },
        frame);
    for (int i = 0; i < 10; ++i)
        frame();
    int after = CountOverlayPixels(display, window);
    printf("info: %s\ntext: %s\nscreenshot: %s\nunknown key: %s\noverlay pixels: %d without the message, %d with it\n", info.c_str(), text.c_str(),
           screenshot.c_str(), unknownKey.c_str(), before, after);
    if (info.rfind("ok ", 0) != 0 || info.find(" 800x600 focused=1 menu=0") == std::string::npos)
        return Fail("the remote control does not describe the game");
    if (rgb.empty())
        return Fail("the remote control did not send the screenshot");
    for (size_t i = 0; i < rgb.size(); ++i)
        if (abs(rgb[i] - static_cast<int>(kClear[i % 3] * 255.0f + 0.5f)) > 3)
            return Fail("the screenshot does not show the frame of the game alone");
    if (text != "ok" || unknownKey.rfind("error unknown key nokey", 0) != 0)
        return Fail("the remote control does not answer its commands");
    if (!memoryFailure.empty())
        return Fail(memoryFailure.c_str());
    if (!toolsFailure.empty())
        return Fail(toolsFailure.c_str());
    if (!engineFailure.empty())
        return Fail(engineFailure.c_str());
    if (!advancedFailure.empty())
        return Fail(advancedFailure.c_str());
    if (after < before + 1000)
        return Fail("the message of the assistant is not drawn");

    // An engine call another thread waits for, as the Engine tab sends them,
    // runs on the thread that reads the events of the game, and only there:
    // not on the thread of the remote control when info reads the events of
    // its own X connection while the game reads none. Mesa's GLX reads them
    // in glXSwapBuffers() too, so with GLX the call may run before that.
    if (getenv("UIH_TEST_GAME_THREAD")) {
        std::string queued;
        std::string during;
        std::string ran;
        WhileRendering(
            [&] {
                RemoteClient client;
                if (!client.Open())
                    return;
                holdEvents = true;
                for (int held = frames + 2; frames < held;)
                    usleep(1000);
                queued = RemotePayload(client, client.Request("tool test_queue_call"));
                usleep(200000);
                client.Request("info");
                usleep(100000);
                during = RemotePayload(client, client.Request("tool test_queued_call"));
                holdEvents = false;
                for (int i = 0; i < 100; ++i) {
                    ran = RemotePayload(client, client.Request("tool test_queued_call"));
                    if (ran != "pending")
                        break;
                    usleep(50000);
                }
            },
            frame);
        printf("queued call: %s, while the game read no events: %s, then: %s\n", queued.c_str(), during.c_str(), ran.c_str());
        if (queued != "queued")
            return Fail("the test tools of UIH_TEST_GAME_THREAD did not answer");
        if (during != "pending" && during != "main")
            return Fail("an engine call ran on another thread while the game read no events: the remote control ran it on its own");
        if (ran != "main")
            return Fail("the engine call did not run on the thread that reads the events of the game");
    }

    // Holds u through the remote control: the answer, and whether the window
    // received the press and the release.
    auto pressU = [&](bool& received) {
        int pressesBefore = presses;
        int releasesBefore = releases;
        std::string answer;
        WhileRendering(
            [&] {
                RemoteClient client;
                if (client.Open())
                    answer = client.Request("key u 100");
            },
            frame);
        for (int i = 0; i < 10; ++i)
            frame();
        received = presses > pressesBefore && releases > releasesBefore;
        return answer;
    };
    auto setFocus = [&](Window focus, int pointerX, int pointerY) {
        XWarpPointer(display, None, DefaultRootWindow(display), 0, 0, 0, 0, pointerX, pointerY);
        XSetInputFocus(display, focus, RevertToNone, CurrentTime);
        XSync(display, False);
    };

    bool focusedReceived = false;
    std::string focusedKey = pressU(focusedReceived);
    setFocus(None, 400, 300);
    bool unfocusedReceived = false;
    std::string unfocusedKey = pressU(unfocusedReceived);
    // With the root window as the focus, keys go to the window under the
    // pointer, here beside the game window on the 1280x720 screen.
    setFocus(DefaultRootWindow(display), 1200, 700);
    bool rootReceived = false;
    std::string rootKey = pressU(rootReceived);

    // The layout changes while the game runs: u moves to a free keycode.
    setFocus(window, 400, 300);
    int minKeycode = 0;
    int maxKeycode = 0;
    XDisplayKeycodes(display, &minKeycode, &maxKeycode);
    int perKeycode = 0;
    KeySym* keysyms = XGetKeyboardMapping(display, static_cast<KeyCode>(minKeycode), maxKeycode - minKeycode + 1, &perKeycode);
    KeyCode oldKeycode = XKeysymToKeycode(display, XK_u);
    int freeKeycode = 0;
    for (int keycode = maxKeycode; keycode >= minKeycode && !freeKeycode; --keycode) {
        bool empty = true;
        for (int i = 0; i < perKeycode; ++i)
            empty = empty && keysyms[(keycode - minKeycode) * perKeycode + i] == NoSymbol;
        if (empty)
            freeKeycode = keycode;
    }
    std::vector<KeySym> oldSymbols(keysyms + (oldKeycode - minKeycode) * perKeycode, keysyms + (oldKeycode - minKeycode + 1) * perKeycode);
    XFree(keysyms);
    if (!freeKeycode || !oldKeycode)
        return Fail("the X server has no free keycode to move u to");
    std::vector<KeySym> none(perKeycode, NoSymbol);
    KeySym u[1] = {XK_u};
    XChangeKeyboardMapping(display, freeKeycode, 1, u, 1);
    XChangeKeyboardMapping(display, oldKeycode, perKeycode, none.data(), 1);
    XSync(display, False);
    for (int i = 0; i < 10; ++i)
        frame();
    bool remappedReceived = false;
    std::string remappedKey = pressU(remappedReceived);
    XChangeKeyboardMapping(display, oldKeycode, perKeycode, oldSymbols.data(), 1);
    XChangeKeyboardMapping(display, freeKeycode, 1, none.data(), 1);
    XSync(display, False);
    for (int i = 0; i < 10; ++i)
        frame();

    // Typing with Shift, a move and a drag through XTEST, the window focused.
    typed.clear();
    std::string typeAnswer;
    std::string moveAnswer;
    std::string dragAnswer;
    WhileRendering(
        [&] {
            RemoteClient client;
            if (client.Open()) {
                typeAnswer = client.Request("type Hi!");
                moveAnswer = client.Request("move " + std::to_string(kMove[0]) + " " + std::to_string(kMove[1]));
                dragAnswer = client.Request("drag " + std::to_string(kDragFrom[0]) + " " + std::to_string(kDragFrom[1]) + " " + std::to_string(kDragTo[0]) + " " +
                                            std::to_string(kDragTo[1]) + " left 200");
            }
        },
        frame);
    for (int i = 0; i < 20; ++i)
        frame();
    printf("type: %s, the window got \"%s\"\nmove: %s, %d moves\ndrag: %s, %d presses, %d moves, %d releases\n", typeAnswer.c_str(), typed.c_str(),
           moveAnswer.c_str(), moves, dragAnswer.c_str(), dragPresses, dragMoves, dragReleases);
    if (typeAnswer.rfind("ok typed 3 characters as keyboard input", 0) != 0 || typed != "Hi!")
        return Fail("the text typed by the remote control did not reach the window");
    if (moveAnswer.rfind("ok moved the pointer", 0) != 0 || moves == 0)
        return Fail("the pointer moved by the remote control did not reach the window");
    if (dragAnswer.rfind("ok sent as mouse input", 0) != 0 || dragPresses == 0 || dragMoves < 3 || dragReleases == 0)
        return Fail("the drag of the remote control did not reach the window");

    // Right clicks through the remote control: the answer, and whether the
    // window received the press and the release at kClick.
    auto rightClick = [&](bool& received) {
        int pressesBefore = clickPresses;
        int releasesBefore = clickReleases;
        std::string answer;
        WhileRendering(
            [&] {
                RemoteClient client;
                if (client.Open())
                    answer = client.Request("click " + std::to_string(kClick[0]) + " " + std::to_string(kClick[1]) + " right 50");
            },
            frame);
        for (int i = 0; i < 10; ++i)
            frame();
        received = clickPresses > pressesBefore && clickReleases > releasesBefore;
        return answer;
    };
    bool focusedClicked = false;
    std::string focusedClick = rightClick(focusedClicked);
    setFocus(None, 1200, 700);
    bool unfocusedClicked = false;
    std::string unfocusedClick = rightClick(unfocusedClicked);
    std::string outside;
    WhileRendering(
        [&] {
            RemoteClient client;
            if (client.Open())
                outside = client.Request("click 800 10");
        },
        frame);
    unlink(RemoteSocketPath().c_str());

    printf("focused: %s, received %d\nwithout the focus: %s, received %d\nroot window focused, pointer outside: %s, received %d\n"
           "u moved to keycode %d: %s, received %d\n",
           focusedKey.c_str(), focusedReceived, unfocusedKey.c_str(), unfocusedReceived, rootKey.c_str(), rootReceived, freeKeycode,
           remappedKey.c_str(), remappedReceived);
    if (focusedKey.rfind("ok sent as keyboard input", 0) != 0 || !focusedReceived)
        return Fail("the keys of the remote control did not reach the focused window");
    if (unfocusedKey.rfind("ok sent as window events", 0) != 0 || !unfocusedReceived)
        return Fail("the keys of the remote control did not reach the window without the focus");
    if (rootKey.rfind("ok sent as window events", 0) != 0 || !rootReceived)
        return Fail("the keys of the remote control went to the window under the pointer");
    if (!remappedReceived)
        return Fail("the remote control pressed u where the previous keyboard layout had it");
    printf("right click, focused: %s, received %d\nright click without the focus: %s, received %d\nclick outside: %s\n", focusedClick.c_str(),
           focusedClicked, unfocusedClick.c_str(), unfocusedClicked, outside.c_str());
    if (focusedClick.rfind("ok sent as mouse input", 0) != 0 || !focusedClicked)
        return Fail("the clicks of the remote control did not reach the focused window");
    if (unfocusedClick.rfind("ok sent as window events", 0) != 0 || !unfocusedClicked)
        return Fail("the clicks of the remote control did not reach the window without the focus");
    if (outside.rfind("error the point is outside the game window", 0) != 0)
        return Fail("the remote control clicked outside the game window");
    printf("PASS: %s remote control\n", name.c_str());
    return 0;
}


// Color of the probe that tests/input_preload.cpp draws, red until the wheel
// turned down in the menu, then green.
bool ProbeGreen(Display* display, Window window) {
    XImage* image = XGetImage(display, window, kInputProbe[0], kInputProbe[1], 1, 1, AllPlanes, ZPixmap);
    if (!image)
        return false;
    unsigned long pixel = XGetPixel(image, 0, 0);
    XDestroyImage(image);
    return ((pixel >> 8) & 0xff) > 200 && ((pixel >> 16) & 0xff) < 60;
}

// While the menu is open, the host reads no key or button presses and no
// motion, but the releases of keys held when it opened; the wheel scrolls
// the menu. Before and after, the host reads everything.
int RunInput(Display* display, Window window, Host& host, const std::string& name) {
    struct Seen {
        int keyPresses = 0;
        int keyReleases = 0;
        int buttonPresses = 0;
        int motions = 0;
    } seen;
    XSelectInput(display, window, StructureNotifyMask | KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask);
    auto run = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) {
            while (XPending(display)) {
                XEvent event;
                XNextEvent(display, &event);
                if (event.type == KeyPress && XLookupKeysym(&event.xkey, 0) == XK_a)
                    ++seen.keyPresses;
                else if (event.type == KeyRelease && XLookupKeysym(&event.xkey, 0) == XK_a)
                    ++seen.keyReleases;
                else if (event.type == ButtonPress)
                    ++seen.buttonPresses;
                else if (event.type == MotionNotify)
                    ++seen.motions;
            }
            host.Frame();
            usleep(5000);
        }
    };
    auto move = [&](int x, int y) {
        XTestFakeMotionEvent(display, DefaultScreen(display), x, y, CurrentTime);
        XFlush(display);
    };
    auto click = [&](unsigned button) {
        XTestFakeButtonEvent(display, button, True, CurrentTime);
        XTestFakeButtonEvent(display, button, False, CurrentTime);
        XFlush(display);
    };
    // Presses, releases, a click, the wheel and motion, away from the probe.
    auto everything = [&] {
        seen = Seen{};
        move(600, 450);
        if (!PressKey(display, window, XK_a))
            return false;
        run(10);
        move(620, 470);
        click(1);
        click(5);
        run(10);
        HoldKey(display, XK_a, false);
        run(20);
        return true;
    };
    auto toggleMenu = [&] {
        if (!PressKey(display, window, XK_Insert))
            return false;
        run(5);
        HoldKey(display, XK_Insert, false);
        run(60);
        return true;
    };

    run(60);
    if (!everything())
        return Skip("the host window does not have the focus");
    printf("menu closed: %d key presses, %d key releases, %d button presses, %d motions\n", seen.keyPresses, seen.keyReleases, seen.buttonPresses, seen.motions);
    if (!seen.keyPresses || !seen.keyReleases || seen.buttonPresses < 2 || !seen.motions)
        return Fail("the host did not read its input before the menu opened");

    if (!toggleMenu())
        return Skip("the host window lost the focus");
    if (CountOverlayPixels(display, window) < kWidth * kHeight / 100)
        return Fail("overlay is not visible on screen");
    if (ProbeGreen(display, window))
        return Fail("the probe is green before the wheel turned");
    if (!everything())
        return Skip("the host window lost the focus");
    printf("menu open: %d key presses, %d key releases, %d button presses, %d motions\n", seen.keyPresses, seen.keyReleases, seen.buttonPresses, seen.motions);
    if (seen.keyPresses || seen.buttonPresses || seen.motions)
        return Fail("the host read presses or motion while the menu was open");
    if (!seen.keyReleases)
        return Fail("the host did not read the release of a key held while the menu was open");
    if (!ProbeGreen(display, window))
        return Fail("the wheel did not reach the menu");

    if (!toggleMenu())
        return Skip("the host window lost the focus");
    if (!everything())
        return Skip("the host window lost the focus");
    printf("menu closed again: %d key presses, %d key releases, %d button presses, %d motions\n", seen.keyPresses, seen.keyReleases, seen.buttonPresses, seen.motions);
    if (!seen.keyPresses || !seen.keyReleases || seen.buttonPresses < 2 || !seen.motions)
        return Fail("the host did not read its input after the menu closed");
    printf("PASS: %s input\n", name.c_str());
    return 0;
}


// tests/fault_preload.cpp faults in the first frame of the menu: the overlay
// must be removed while the host keeps rendering, and the menu key must
// bring it back.
int RunFault(Display* display, Window window, Host& host, const std::string& name) {
    const int visible = kWidth * kHeight / 100;
    auto run = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) {
            PumpEvents(display);
            host.Frame();
            usleep(5000);
        }
    };
    auto pressMenuKey = [&] {
        if (!PressKey(display, window, XK_Insert))
            return false;
        run(5);
        HoldKey(display, XK_Insert, false);
        return true;
    };

    run(90);
    if (!pressMenuKey())
        return Skip("the host window does not have the focus");
    run(120);
    int pixels = CountOverlayPixels(display, window);
    printf("after the fault: %d overlay pixels, the host still renders\n", pixels);
    if (pixels >= visible)
        return Fail("overlay is still visible after the fault");
    if (!pressMenuKey())
        return Skip("the host window lost the focus");
    run(120);
    pixels = CountOverlayPixels(display, window);
    printf("after the menu key: %d overlay pixels\n", pixels);
    if (pixels < visible)
        return Fail("the menu key did not bring the overlay back after the fault");
    if (host.ValidationErrors() > 0)
        return Fail("the validation layer reported errors");
    printf("PASS: %s fault\n", name.c_str());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    // Line by line, so that a test that times out shows how far it went.
    setvbuf(stdout, nullptr, _IOLBF, 0);
    Options options;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--api" && i + 1 < argc) options.api = argv[++i];
        else if (arg == "--egl") options.egl = true;
        else if (arg == "--lookup") options.lookup = true;
        else if (arg == "--device-proc-addr") options.deviceProcAddr = true;
        else if (arg == "--transfer-only") options.transferOnly = true;
        else if (arg == "--vulkan-library" && i + 1 < argc) options.vulkanLibrary = argv[++i];
        else if (arg == "--menu-key" && i + 1 < argc) options.menuKey = static_cast<int>(strtol(argv[++i], nullptr, 0));
        else if (arg == "--unload-key" && i + 1 < argc) options.unloadKey = static_cast<int>(strtol(argv[++i], nullptr, 0));
        else if (arg == "--resize") options.resize = true;
        else if (arg == "--reload") options.reload = true;
        else if (arg == "--second-window") options.secondWindow = true;
        else if (arg == "--recreate-context") options.recreateContext = true;
        else if (arg == "--bound-framebuffer") options.boundFramebuffer = true;
        else if (arg == "--swap-with-damage") options.swapWithDamage = true;
        else if (arg == "--remote") options.remote = true;
        else if (arg == "--engine" && i + 1 < argc) options.engine = argv[++i];
        else if (arg == "--mono" && i + 2 < argc) options.mono = argv[++i], options.monoAssembly = argv[++i];
        else if (arg == "--mono-root" && i + 1 < argc) options.monoRoot = argv[++i];
        else if (arg == "--unreal" && i + 1 < argc) options.unreal = atoi(argv[++i]);
        else if (arg == "--dump-sdk" && i + 1 < argc) options.dumpSdk = argv[++i];
        else if (arg == "--sdk-test" && i + 1 < argc) options.sdkTest = argv[++i];
        else if (arg == "--input" && i + 1 < argc) options.input = argv[++i];
        else if (arg == "--fault") options.fault = "env";
    }
    if (options.api != "opengl" && options.api != "vulkan") {
        printf("usage: LD_PRELOAD=Universal-ImGui-Hook.so uih_host --api opengl|vulkan [--egl] [--lookup] [--device-proc-addr] [--transfer-only] [--vulkan-library path] [--menu-key keysym] [--unload-key keysym] [--resize] [--reload] [--second-window] [--recreate-context] [--bound-framebuffer] [--swap-with-damage] [--remote [--engine fake-runtime] [--mono runtime Game.dll [--mono-root dir]] [--unreal 4|5 [--dump-sdk path]]] [--unreal 4|5 --sdk-test library]\n");
        return 2;
    }
    setvbuf(stdout, nullptr, _IOLBF, 0);

    if (!options.engine.empty()) {
        if (!LoadFakeEngine(options.engine, g_engine))
            return Fail("the fake Unity runtime does not load");
        // As Unity's main thread, attached to the runtime, which runs the calls.
        g_engine.attachMain();
        g_engineThread = EngineThreadId();
        g_engineLoaded = true;
    }
    if (!options.mono.empty()) {
        std::string error;
        if (!StartRealMono(options.mono, options.monoAssembly, options.monoRoot, g_mono, error))
            return Fail(error.c_str());
        g_monoLoaded = true;
    }
    if (options.unreal && !StartFakeUnreal(options.unreal, g_unreal))
        return Fail("--unreal takes 4 or 5");
    g_sdkCopy = options.dumpSdk;
    Display* display = XOpenDisplay(nullptr);
    if (!display)
        return Skip("no X server");
    // The SDK's test runs without the hook, as a DLL of a user would.
    if (options.sdkTest.empty() && !CallerSeenThroughHook())
        return Fail("the hook is not preloaded, or its dlsym() hides the caller from the C library");

    VisualID visual = XVisualIDFromVisual(DefaultVisual(display, DefaultScreen(display)));
    auto createHost = [&]() -> std::unique_ptr<Host> {
        if (options.api == "vulkan")
            return CreateVulkanHost();
        std::unique_ptr<OpenGLHost> openGL;
        if (options.egl)
            openGL = std::make_unique<EglHost>();
        else
            openGL = std::make_unique<GlxHost>();
        visual = openGL->ChooseVisual(display);
        return openGL;
    };
    std::unique_ptr<Host> host = createHost();
    std::string name = options.api + (options.egl ? " egl" : "") + (options.lookup ? " lookup" : "") + (options.deviceProcAddr ? " device-proc-addr" : "") +
                       (options.transferOnly ? " transfer-only" : "") + (options.swapWithDamage ? " swap-with-damage" : "") + (options.vulkanLibrary.empty() ? "" : " " + options.vulkanLibrary);

    Window window = visual ? CreateHostWindow(display, visual) : 0;
    if (!window || !host->Init({display, window}, options))
        return Skip((name + " is not available on this machine").c_str());
    if (options.secondWindow) {
        std::unique_ptr<Host> secondHost = createHost();
        Window second = CreateHostWindow(display, visual, kSecondWindow[0], kSecondWindow[1], kSecondWindow[2], kSecondWindow[3]);
        if (!second || !secondHost->Init({display, second}, options))
            return Fail("the second window could not render");
        return RunSecondWindow(display, window, *host, second, *secondHost, name);
    }
    if (!options.sdkTest.empty())
        return RunSdkTest(display, window, *host, options.sdkTest);
    if (options.remote)
        return RunRemote(display, window, *host, name);
    if (options.input == "x11")
        return RunInput(display, window, *host, name);
    if (!options.fault.empty())
        return RunFault(display, window, *host, name);
    return Run(display, window, *host, name, options);
}
