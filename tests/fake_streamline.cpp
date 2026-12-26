// Stand-in for NVIDIA Streamline (sl.interposer.dll) in the streamline
// scenario. As the real one, it intercepts the creation of swap chains, must
// not be entered by another thread while it loads its plugins, and returns
// swap chains whose methods are its own instead of those of dxgi.dll.
#include <windows.h>

#include <dxgi1_5.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

#define FAKE_EXPORT extern "C" __declspec(dllexport)

namespace {

constexpr size_t kPresent = 8;
constexpr size_t kCreateSwapChain = 10;
constexpr size_t kResizeBuffers = 13;
constexpr size_t kCreateSwapChainForHwnd = 15;
constexpr size_t kPresent1 = 22;
constexpr size_t kCreateSwapChainForComposition = 24;
constexpr size_t kSetColorSpace1 = 38;
constexpr size_t kResizeBuffers1 = 39;
// IDXGISwapChain4 has 41 methods; dxgi.dll calls private ones after them.
constexpr size_t kSwapChainMethods = 128;

using CreateSwapChainFn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
using CreateSwapChainForHwndFn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
                                                             const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
using CreateSwapChainForCompositionFn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*, IUnknown*, const DXGI_SWAP_CHAIN_DESC1*, IDXGIOutput*,
                                                                    IDXGISwapChain1**);

CreateSwapChainFn g_createSwapChain = nullptr;
CreateSwapChainForHwndFn g_createSwapChainForHwnd = nullptr;
CreateSwapChainForCompositionFn g_createSwapChainForComposition = nullptr;

std::atomic<bool> g_loading{false};
// Calls that entered while the plugins were loading: the real one loads them twice and crashes.
std::atomic<int> g_early{0};

void** g_native = nullptr;
void* g_wrapped[kSwapChainMethods] = {};

void**& Methods(void* object) { return *static_cast<void***>(object); }

template <size_t Index, typename... Args>
HRESULT STDMETHODCALLTYPE Forward(void* self, Args... args) {
    return reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(void*, Args...)>(g_native[Index])(self, args...);
}

template <typename Fn>
void* Address(Fn fn) { return reinterpret_cast<void*>(fn); }

void Enter() {
    if (g_loading)
        ++g_early;
}

// Gives the swap chain a table of methods that lead here.
void Wrap(void* swapChain) {
    if (!g_native) {
        g_native = Methods(swapChain);
        memcpy(g_wrapped, g_native, sizeof(g_wrapped));
        g_wrapped[kPresent] = Address(&Forward<kPresent, UINT, UINT>);
        g_wrapped[kResizeBuffers] = Address(&Forward<kResizeBuffers, UINT, UINT, UINT, DXGI_FORMAT, UINT>);
        g_wrapped[kPresent1] = Address(&Forward<kPresent1, UINT, UINT, const DXGI_PRESENT_PARAMETERS*>);
        g_wrapped[kSetColorSpace1] = Address(&Forward<kSetColorSpace1, DXGI_COLOR_SPACE_TYPE>);
        g_wrapped[kResizeBuffers1] = Address(&Forward<kResizeBuffers1, UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*, IUnknown* const*>);
    }
    if (Methods(swapChain) == g_native)
        Methods(swapChain) = g_wrapped;
}

HRESULT STDMETHODCALLTYPE CreateSwapChain(IDXGIFactory* factory, IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** swapChain) {
    Enter();
    HRESULT hr = g_createSwapChain(factory, device, desc, swapChain);
    if (SUCCEEDED(hr))
        Wrap(*swapChain);
    return hr;
}

HRESULT STDMETHODCALLTYPE CreateSwapChainForHwnd(IDXGIFactory2* factory, IUnknown* device, HWND window, const DXGI_SWAP_CHAIN_DESC1* desc,
                                                 const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen, IDXGIOutput* output, IDXGISwapChain1** swapChain) {
    Enter();
    HRESULT hr = g_createSwapChainForHwnd(factory, device, window, desc, fullscreen, output, swapChain);
    if (SUCCEEDED(hr))
        Wrap(*swapChain);
    return hr;
}

HRESULT STDMETHODCALLTYPE CreateSwapChainForComposition(IDXGIFactory2* factory, IUnknown* device, const DXGI_SWAP_CHAIN_DESC1* desc,
                                                        IDXGIOutput* output, IDXGISwapChain1** swapChain) {
    Enter();
    HRESULT hr = g_createSwapChainForComposition(factory, device, desc, output, swapChain);
    if (SUCCEEDED(hr))
        Wrap(*swapChain);
    return hr;
}

template <typename Fn>
bool Replace(void** methods, size_t index, Fn detour, Fn& original) {
    DWORD protection = 0;
    if (!VirtualProtect(&methods[index], sizeof(void*), PAGE_READWRITE, &protection))
        return false;
    original = reinterpret_cast<Fn>(methods[index]);
    methods[index] = Address(detour);
    VirtualProtect(&methods[index], sizeof(void*), protection, &protection);
    return true;
}

} // namespace

// The exports of Streamline the hook uses. 0 is success.

FAKE_EXPORT int slGetNewFrameToken(void** token, const uint32_t*) {
    static int frame = 0;
    ++frame;
    *token = &frame;
    return 0;
}

FAKE_EXPORT int slGetNativeInterface(void* proxy, void** native) {
    Enter();
    if (!proxy || !native)
        return 1;
    if (g_native && Methods(proxy) == g_wrapped)
        Methods(proxy) = g_native;
    *native = proxy;
    static_cast<IUnknown*>(proxy)->AddRef();
    return 0;
}

// Driven by the scenario.

// Starts to intercept the factories of dxgi.dll, with the plugins still loading.
FAKE_EXPORT bool FakeStreamlineStart() {
    IDXGIFactory2* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return false;
    void** methods = Methods(factory);
    g_loading = true;
    bool replaced = Replace(methods, kCreateSwapChain, &CreateSwapChain, g_createSwapChain) &&
                    Replace(methods, kCreateSwapChainForHwnd, &CreateSwapChainForHwnd, g_createSwapChainForHwnd) &&
                    Replace(methods, kCreateSwapChainForComposition, &CreateSwapChainForComposition, g_createSwapChainForComposition);
    factory->Release();
    return replaced;
}

FAKE_EXPORT void FakeStreamlineLoaded() { g_loading = false; }

FAKE_EXPORT int FakeStreamlineEarlyCalls() { return g_early; }
