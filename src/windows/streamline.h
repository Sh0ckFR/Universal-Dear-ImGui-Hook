#pragma once

// NVIDIA Streamline (sl.interposer.dll: DLSS, frame generation, Reflex) wraps
// the D3D and DXGI objects of the process.
//
// It loads its plugins on the first graphics call it intercepts, and checks
// whether they are loaded before it takes its lock. A call of this library
// while the game makes its first one loads them twice: sl.pcl.dll registers
// its trace provider again and fails fast (0xC0000409). WaitUntilReady()
// keeps the library away from Direct3D until the game generates frames.
//
// Its wrappers also stand in for the swap chain created to read the methods
// of DXGI: the hooks would land in Streamline instead of dxgi.dll.
// CreateProbeSwapChain() returns one of Windows.

#include "platform.h"

#include <d3d12.h>
#include <dxgi1_4.h>

namespace uih::detail::streamline {

inline HMODULE Module() { return GetModuleHandleW(L"sl.interposer.dll"); }

// Games ask for a token per frame, after the device exists and the plugins are loaded.
constexpr int kReadyFrames = 30;
// For a game that never asks for one: its device was created long before.
constexpr ULONGLONG kReadyFallbackMs = 60000;

using GetNewFrameTokenFn = int (*)(void** token, const uint32_t* frameIndex);
inline GetNewFrameTokenFn g_getNewFrameToken = nullptr;
inline std::atomic<int> g_frames{0};

inline int HookGetNewFrameToken(void** token, const uint32_t* frameIndex) {
    ScopedCall call;
    if (g_frames.load(std::memory_order_relaxed) < kReadyFrames)
        ++g_frames;
    return g_getNewFrameToken(token, frameIndex);
}

// False when `stopEvent` is set first. Only the worker thread calls it.
inline bool WaitUntilReady(HANDLE stopEvent) {
    static bool ready = false;
    HMODULE module = Module();
    if (ready || !module)
        return true;
    if (void* target = GetProc<void*>(module, "slGetNewFrameToken"))
        CreateHook("slGetNewFrameToken", target, reinterpret_cast<void*>(HookGetNewFrameToken), reinterpret_cast<void**>(&g_getNewFrameToken));
    ULONGLONG start = GetTickCount64();
    while (g_frames < kReadyFrames && GetTickCount64() - start < kReadyFallbackMs)
        if (WaitForSingleObject(stopEvent, 100) == WAIT_OBJECT_0)
            return false;
    Log("Streamline ready after %d frames", g_frames.load());
    ready = true;
    return true;
}

// Replaces a wrapper with the object it wraps. Other objects are left as they are.
template <typename T>
void Unwrap(T*& object) {
    using GetNativeInterfaceFn = int (*)(void* proxy, void** native); // 0 is success
    HMODULE module = Module();
    auto getNative = module ? GetProc<GetNativeInterfaceFn>(module, "slGetNativeInterface") : nullptr;
    IUnknown* native = nullptr;
    if (!object || !getNative || getNative(object, reinterpret_cast<void**>(&native)) != 0 || !native)
        return;
    T* typed = nullptr;
    if (SUCCEEDED(native->QueryInterface(IID_PPV_ARGS(&typed)))) {
        object->Release();
        object = typed;
    }
    native->Release();
}

// A D3D12 swap chain without a window. Null on failure: the caller checks
// that its methods are those of Windows.
inline IDXGISwapChain* CreateProbeSwapChain() {
    using CreateDXGIFactory1Fn = HRESULT(WINAPI*)(REFIID, void**);
    using D3D12CreateDeviceFn = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
    HMODULE dxgi = GetModuleHandleW(L"dxgi.dll");
    HMODULE d3d12 = GetModuleHandleW(L"d3d12.dll");
    auto createFactory = dxgi ? GetProc<CreateDXGIFactory1Fn>(dxgi, "CreateDXGIFactory1") : nullptr;
    auto createDevice = d3d12 ? GetProc<D3D12CreateDeviceFn>(d3d12, "D3D12CreateDevice") : nullptr;
    if (!createFactory || !createDevice)
        return nullptr;

    IDXGIFactory2* factory = nullptr;
    ID3D12Device* device = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    IDXGISwapChain1* swapChain = nullptr;
    if (SUCCEEDED(createFactory(IID_PPV_ARGS(&factory))) && SUCCEEDED(createDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
        Unwrap(factory);
        Unwrap(device);
        D3D12_COMMAND_QUEUE_DESC queueDesc{};
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = 64;
        desc.Height = 64;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        if (SUCCEEDED(device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue))) &&
            SUCCEEDED(factory->CreateSwapChainForComposition(queue, &desc, nullptr, &swapChain)))
            Unwrap(swapChain);
    }
    Release(queue);
    Release(device);
    Release(factory);
    return swapChain;
}

} // namespace uih::detail::streamline
