// Host application rendering a solid color with one graphics API, then
// starting the hook in-process and checking that the overlay gets drawn and
// torn down cleanly.
#include "uih.h"

#include "host.h"
#include "remote_memory.h"
#include "remote_advanced.h"
#include "remote_time.h"
#include "remote_engine.h"
#include "remote_code.h"
#define UIH_TEST_TOOLS_HOOK
#include "remote_tools.h"

#include <d3d10_1.h>
#include <d3d11.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <d3d9.h>
#include <dbghelp.h>
#include <dcomp.h>
#include <dxgi1_4.h>
#include <GL/gl.h>
#define GL_APIENTRY APIENTRY
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <xinput.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "MinHook.h"
#include "imgui.h"
#include "imgui_internal.h"

namespace {

template <typename T>
void Release(T*& object) {
    if (object) {
        object->Release();
        object = nullptr;
    }
}

// D3D9 -------------------------------------------------------------------

// Renders like many D3D9 games: several scenes per frame, one of them into a
// texture that is still bound when the frame is presented.
// 0 with --bench: the frames are not held to the refresh rate.
UINT g_syncInterval = 1;

struct D3D9Host : Host {
    bool ex = false;
    bool srgb = false;
    IDirect3D9* d3d = nullptr;
    IDirect3D9Ex* d3dEx = nullptr;
    IDirect3DDevice9* device = nullptr;
    IDirect3DDevice9Ex* deviceEx = nullptr;
    IDirect3DSurface9* backBuffer = nullptr;
    IDirect3DTexture9* texture = nullptr;
    IDirect3DSurface9* offscreen = nullptr;
    D3DPRESENT_PARAMETERS present{};

    explicit D3D9Host(bool useEx) : ex(useEx) {}

    bool CreateTargets() {
        return SUCCEEDED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer)) &&
               SUCCEEDED(device->CreateTexture(256, 256, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &texture, nullptr)) &&
               SUCCEEDED(texture->GetSurfaceLevel(0, &offscreen));
    }

    bool Resize(int width, int height) override {
        Release(offscreen);
        Release(texture);
        Release(backBuffer);
        present.BackBufferWidth = width;
        present.BackBufferHeight = height;
        HRESULT hr = ex ? deviceEx->ResetEx(&present, nullptr) : device->Reset(&present);
        return SUCCEEDED(hr) && CreateTargets();
    }

    UINT FullscreenRefreshRate() {
        IDirect3D9* api = ex ? d3dEx : d3d;
        UINT best = 0;
        D3DDISPLAYMODE mode{};
        for (UINT i = 0; i < api->GetAdapterModeCount(D3DADAPTER_DEFAULT, D3DFMT_X8R8G8B8); ++i)
            if (SUCCEEDED(api->EnumAdapterModes(D3DADAPTER_DEFAULT, D3DFMT_X8R8G8B8, i, &mode)) &&
                mode.Width == static_cast<UINT>(kFullscreen[0]) && mode.Height == static_cast<UINT>(kFullscreen[1]))
                best = std::max(best, mode.RefreshRate);
        return best;
    }

    bool Fullscreen(bool on) override {
        UINT refreshRate = on ? FullscreenRefreshRate() : 0;
        if (on && !refreshRate)
            return false;
        Release(offscreen);
        Release(texture);
        Release(backBuffer);
        present.Windowed = !on;
        present.BackBufferWidth = on ? kFullscreen[0] : kWidth;
        present.BackBufferHeight = on ? kFullscreen[1] : kHeight;
        present.BackBufferFormat = on ? D3DFMT_X8R8G8B8 : D3DFMT_UNKNOWN;
        present.FullScreen_RefreshRateInHz = refreshRate;
        D3DDISPLAYMODEEX mode{sizeof(mode), present.BackBufferWidth, present.BackBufferHeight, refreshRate, D3DFMT_X8R8G8B8,
                              D3DSCANLINEORDERING_PROGRESSIVE};
        HRESULT hr = ex ? deviceEx->ResetEx(&present, on ? &mode : nullptr) : device->Reset(&present);
        return SUCCEEDED(hr) && CreateTargets();
    }

    bool Init(HWND window, const Options& options) override {
        if (options.format == "float")
            return false;
        srgb = options.format == "srgb";
        present.Windowed = TRUE;
        present.SwapEffect = D3DSWAPEFFECT_DISCARD;
        if (options.benchFrames > 0)
            present.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
        present.hDeviceWindow = window;
        if (ex) {
            if (FAILED(Direct3DCreate9Ex(D3D_SDK_VERSION, &d3dEx)) ||
                FAILED(d3dEx->CreateDeviceEx(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING, &present, nullptr, &deviceEx)))
                return false;
            device = deviceEx;
            device->AddRef();
        } else {
            d3d = Direct3DCreate9(D3D_SDK_VERSION);
            if (!d3d || FAILED(d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING, &present, &device)))
                return false;
        }
        return CreateTargets();
    }

    void Frame() override {
        device->SetRenderTarget(0, backBuffer);
        device->SetRenderState(D3DRS_SRGBWRITEENABLE, srgb);
        const float* clear = ClearColor();
        auto channel = [&](int i) { return static_cast<int>(clear[i] * 255.0f + 0.5f); };
        device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(channel(0), channel(1), channel(2)), 1.0f, 0);
        device->BeginScene();
        device->EndScene();
        device->SetRenderTarget(0, offscreen);
        device->BeginScene();
        device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(255, 255, 255), 1.0f, 0);
        device->EndScene();
        device->BeginScene();
        device->EndScene();
        if (ex)
            deviceEx->PresentEx(nullptr, nullptr, nullptr, nullptr, 0);
        else
            device->Present(nullptr, nullptr, nullptr, nullptr);
    }

    ~D3D9Host() override {
        Release(offscreen);
        Release(texture);
        Release(backBuffer);
        Release(deviceEx);
        Release(device);
        Release(d3dEx);
        Release(d3d);
    }
};

// D3D10 ------------------------------------------------------------------

DXGI_FORMAT BackBufferFormat(const Options& options) {
    if (options.format == "srgb")
        return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    if (options.format == "float")
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    if (options.format == "hdr10")
        return DXGI_FORMAT_R10G10B10A2_UNORM;
    return DXGI_FORMAT_R8G8B8A8_UNORM;
}

DXGI_SWAP_CHAIN_DESC SwapChainDesc(HWND window, const Options& options) {
    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferCount = 2;
    desc.BufferDesc.Width = kWidth;
    desc.BufferDesc.Height = kHeight;
    desc.BufferDesc.Format = BackBufferFormat(options);
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.OutputWindow = window;
    desc.SampleDesc.Count = 1;
    desc.Windowed = TRUE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    return desc;
}

DXGI_SWAP_CHAIN_DESC1 CompositionDesc() {
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = kWidth;
    desc.Height = kHeight;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    return desc;
}

// Shows a swap chain made for composition in the window with DirectComposition,
// as the programs that make one do: nothing of it reaches the screen otherwise.
struct CompositionVisual {
    IDCompositionDevice* device = nullptr;
    IDCompositionTarget* target = nullptr;
    IDCompositionVisual* visual = nullptr;

    bool Show(HWND window, IUnknown* swapChain) {
        return SUCCEEDED(DCompositionCreateDevice(nullptr, IID_PPV_ARGS(&device))) && SUCCEEDED(device->CreateTargetForHwnd(window, TRUE, &target)) &&
               SUCCEEDED(device->CreateVisual(&visual)) && SUCCEEDED(visual->SetContent(swapChain)) && SUCCEEDED(target->SetRoot(visual)) &&
               SUCCEEDED(device->Commit());
    }

    ~CompositionVisual() {
        Release(visual);
        Release(target);
        Release(device);
    }
};

// With UIH_TEST_D3D_DEBUG set, the D3D10, 11 and 12 hosts create their
// device with the debug layer, which also checks what the hook does on that
// device, and count the errors it stored.
bool D3DDebug() { return getenv("UIH_TEST_D3D_DEBUG") != nullptr; }
// The debug layer of D3D12 cannot be enabled once the process has a device, as the hook does.
bool g_hookStarted = false;

template <typename Message, typename InfoQueue>
int CountDebugErrors(InfoQueue* queue) {
    if (!queue)
        return 0;
    int errors = 0;
    UINT64 count = queue->GetNumStoredMessages();
    for (UINT64 i = 0; i < count; ++i) {
        SIZE_T size = 0;
        queue->GetMessage(i, nullptr, &size);
        std::vector<char> buffer(size);
        auto* message = reinterpret_cast<Message*>(buffer.data());
        // Severity 0 is corruption, 1 error.
        if (SUCCEEDED(queue->GetMessage(i, message, &size)) && static_cast<int>(message->Severity) <= 1) {
            ++errors;
            printf("DEBUG LAYER ERROR: %.*s\n", static_cast<int>(message->DescriptionByteLength), message->pDescription);
        }
    }
    queue->Release();
    return errors;
}

template <typename InfoQueue, typename Message, typename Device>
int DebugErrors(Device* device) {
    InfoQueue* queue = nullptr;
    if (!D3DDebug() || !device || FAILED(device->QueryInterface(IID_PPV_ARGS(&queue))))
        return 0;
    return CountDebugErrors<Message>(queue);
}

// Exclusive fullscreen through DXGI, as D3D10, 11 and 12 games do: the
// output's mode closest to kFullscreen, set before and after the switch.
bool DxgiFullscreen(IDXGISwapChain* swapChain, bool on) {
    if (!on)
        return SUCCEEDED(swapChain->SetFullscreenState(FALSE, nullptr));
    IDXGIOutput* output = nullptr;
    if (FAILED(swapChain->GetContainingOutput(&output)))
        return false;
    DXGI_SWAP_CHAIN_DESC desc{};
    swapChain->GetDesc(&desc);
    DXGI_MODE_DESC wanted{};
    wanted.Width = kFullscreen[0];
    wanted.Height = kFullscreen[1];
    wanted.Format = desc.BufferDesc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
    DXGI_MODE_DESC mode{};
    HRESULT hr = output->FindClosestMatchingMode(&wanted, &mode, nullptr);
    output->Release();
    if (FAILED(hr))
        return false;
    printf("DXGI mode %ux%u at %u/%u Hz\n", mode.Width, mode.Height, mode.RefreshRate.Numerator, mode.RefreshRate.Denominator);
    BOOL fullscreen = FALSE;
    return SUCCEEDED(swapChain->ResizeTarget(&mode)) && SUCCEEDED(swapChain->SetFullscreenState(TRUE, nullptr)) &&
           SUCCEEDED(swapChain->ResizeTarget(&mode)) && SUCCEEDED(swapChain->GetFullscreenState(&fullscreen, nullptr)) && fullscreen;
}

struct D3D10Host : Host {
    ID3D10Device* device = nullptr;
    IDXGISwapChain* swapChain = nullptr;
    ID3D10RenderTargetView* target = nullptr;

    bool CreateTarget() {
        ID3D10Texture2D* buffer = nullptr;
        if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&buffer))))
            return false;
        HRESULT hr = device->CreateRenderTargetView(buffer, nullptr, &target);
        buffer->Release();
        return SUCCEEDED(hr);
    }

    bool Resize(int width, int height) override {
        Release(target);
        return SUCCEEDED(swapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0)) && CreateTarget();
    }

    bool Fullscreen(bool on) override { return DxgiFullscreen(swapChain, on) && Resize(0, 0); }

    bool Init(HWND window, const Options& options) override {
        DXGI_SWAP_CHAIN_DESC desc = SwapChainDesc(window, options);
        D3D10_DRIVER_TYPE driver = options.warp ? D3D10_DRIVER_TYPE_WARP : D3D10_DRIVER_TYPE_HARDWARE;
        UINT flags = D3DDebug() ? D3D10_CREATE_DEVICE_DEBUG : 0;
        if (FAILED(D3D10CreateDeviceAndSwapChain(nullptr, driver, nullptr, flags, D3D10_SDK_VERSION, &desc, &swapChain, &device)))
            return false;
        return CreateTarget();
    }

    void Frame() override {
        device->ClearRenderTargetView(target, ClearColor());
        swapChain->Present(g_syncInterval, 0);
    }

    int ValidationErrors() const override { return DebugErrors<ID3D10InfoQueue, D3D10_MESSAGE>(device); }

    ~D3D10Host() override {
        Release(target);
        Release(swapChain);
        Release(device);
    }
};

// D3D11 ------------------------------------------------------------------

struct D3D11Host : Host {
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swapChain = nullptr;
    ID3D11RenderTargetView* target = nullptr;
    CompositionVisual composition;

    bool CreateTarget() {
        ID3D11Texture2D* buffer = nullptr;
        if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&buffer))))
            return false;
        HRESULT hr = device->CreateRenderTargetView(buffer, nullptr, &target);
        buffer->Release();
        return SUCCEEDED(hr);
    }

    bool Resize(int width, int height) override {
        Release(target);
        return SUCCEEDED(swapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0)) && CreateTarget();
    }

    bool Fullscreen(bool on) override { return DxgiFullscreen(swapChain, on) && Resize(0, 0); }

    bool InitComposition(HWND window, D3D_DRIVER_TYPE driver, UINT flags) {
        if (FAILED(D3D11CreateDevice(nullptr, driver, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context)))
            return false;
        IDXGIDevice* dxgiDevice = nullptr;
        IDXGIAdapter* adapter = nullptr;
        IDXGIFactory2* factory = nullptr;
        IDXGISwapChain1* swapChain1 = nullptr;
        DXGI_SWAP_CHAIN_DESC1 desc = CompositionDesc();
        if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgiDevice))) && SUCCEEDED(dxgiDevice->GetAdapter(&adapter)) &&
            SUCCEEDED(adapter->GetParent(IID_PPV_ARGS(&factory))))
            factory->CreateSwapChainForComposition(device, &desc, nullptr, &swapChain1);
        Release(factory);
        Release(adapter);
        Release(dxgiDevice);
        swapChain = swapChain1;
        return swapChain && composition.Show(window, swapChain) && CreateTarget();
    }

    bool Init(HWND window, const Options& options) override {
        DXGI_SWAP_CHAIN_DESC desc = SwapChainDesc(window, options);
        D3D_DRIVER_TYPE driver = options.warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
        UINT flags = D3DDebug() ? D3D11_CREATE_DEVICE_DEBUG : 0;
        if (options.composition)
            return InitComposition(window, driver, flags);
        if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, driver, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, &desc, &swapChain, &device, nullptr, &context)))
            return false;
        return CreateTarget();
    }

    void Frame() override {
        context->ClearRenderTargetView(target, ClearColor());
        swapChain->Present(g_syncInterval, 0);
    }

    int ValidationErrors() const override { return DebugErrors<ID3D11InfoQueue, D3D11_MESSAGE>(device); }

    ~D3D11Host() override {
        Release(target);
        Release(swapChain);
        Release(context);
        Release(device);
    }
};

// D3D12 ------------------------------------------------------------------

// Holds the work submitted to a queue for a while: the queue waits for a
// fence that a thread signals once the time is up.
struct GpuGate {
    ID3D12Fence* fence = nullptr;
    std::chrono::milliseconds latency;
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::pair<UINT64, std::chrono::steady_clock::time_point>> pending;
    UINT64 value = 0;
    bool stop = false;
    std::thread thread;

    GpuGate(ID3D12Device* device, int latencyMs) : latency(latencyMs) {
        device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
        thread = std::thread([this] { Run(); });
    }

    void Hold(ID3D12CommandQueue* queue) {
        std::lock_guard<std::mutex> lock(mutex);
        queue->Wait(fence, ++value);
        pending.emplace_back(value, std::chrono::steady_clock::now() + latency);
        wake.notify_one();
    }

    void Run() {
        std::unique_lock<std::mutex> lock(mutex);
        while (!stop) {
            if (pending.empty())
                wake.wait(lock);
            else if (std::chrono::steady_clock::now() < pending.front().second)
                wake.wait_until(lock, pending.front().second);
            else {
                fence->Signal(pending.front().first);
                pending.pop_front();
            }
        }
    }

    ~GpuGate() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stop = true;
        }
        wake.notify_one();
        thread.join();
        fence->Signal(value);
        fence->Release();
    }
};

struct D3D12Host : Host {
    static constexpr UINT kBuffers = 2;
    ID3D12Device* device = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    IDXGISwapChain3* swapChain = nullptr;
    CompositionVisual composition;
    bool hdr10 = false;
    int framesSinceColorSpace = 0;
    ID3D12DescriptorHeap* heap = nullptr;
    ID3D12Resource* buffers[kBuffers] = {};
    D3D12_CPU_DESCRIPTOR_HANDLE targets[kBuffers] = {};
    ID3D12CommandAllocator* allocator = nullptr;
    ID3D12GraphicsCommandList* commandList = nullptr;
    ID3D12Fence* fence = nullptr;
    HANDLE fenceEvent = nullptr;
    UINT64 fenceValue = 0;
    std::shared_ptr<GpuGate> gate;
    // Direct queue of a second device, executing work after the presenting
    // queue every frame, like a video decoder or a tool would.
    ID3D12Device* decoyDevice = nullptr;
    ID3D12CommandQueue* decoyQueue = nullptr;
    ID3D12CommandAllocator* decoyAllocator = nullptr;
    ID3D12GraphicsCommandList* decoyList = nullptr;

    bool CreateDecoy(IDXGIFactory4* factory) {
        IDXGIAdapter* warp = nullptr;
        if (FAILED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp))))
            return false;
        HRESULT hr = D3D12CreateDevice(warp, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&decoyDevice));
        warp->Release();
        D3D12_COMMAND_QUEUE_DESC queueDesc{};
        if (FAILED(hr) || FAILED(decoyDevice->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&decoyQueue))) ||
            FAILED(decoyDevice->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&decoyAllocator))) ||
            FAILED(decoyDevice->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, decoyAllocator, nullptr, IID_PPV_ARGS(&decoyList))))
            return false;
        return SUCCEEDED(decoyList->Close());
    }

    bool Init(HWND window, const Options& options) override {
        IDXGIFactory4* factory = nullptr;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
            return false;
        IDXGIAdapter* adapter = nullptr;
        if (options.warp)
            factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter));
        ID3D12Debug* debug = nullptr;
        if (D3DDebug() && !g_hookStarted && SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) {
            debug->EnableDebugLayer();
            debug->Release();
        }
        HRESULT hr = D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
        Release(adapter);
        if (FAILED(hr)) {
            factory->Release();
            return false;
        }

        D3D12_COMMAND_QUEUE_DESC queueDesc{};
        device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue));
        if (options.gpuLatencyMs > 0)
            gate = std::make_shared<GpuGate>(device, options.gpuLatencyMs);
        // WARP is the decoy's device, which has to differ from the presenting one.
        bool decoyReady = !options.decoyQueue || (!options.warp && CreateDecoy(factory));
        factory->Release();
        return decoyReady && CreateSwapChain(window, options);
    }

    // A host presenting on `window` with the device and the queue of this one.
    std::unique_ptr<Host> ShareDevice(HWND window, const Options& options) override {
        auto shared = std::make_unique<D3D12Host>();
        shared->device = device;
        device->AddRef();
        shared->queue = queue;
        queue->AddRef();
        shared->gate = gate;
        if (!shared->CreateSwapChain(window, options))
            return nullptr;
        return shared;
    }

    bool CreateSwapChain(HWND window, const Options& options) {
        // Flip model swap chains cannot use sRGB formats.
        IDXGIFactory2* factory = nullptr;
        if (options.format == "srgb" || FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
            return false;
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = kWidth;
        desc.Height = kHeight;
        desc.Format = BackBufferFormat(options);
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = kBuffers;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        IDXGISwapChain1* swapChain1 = nullptr;
        Settle(options);
        if (options.composition)
            desc = CompositionDesc();
        HRESULT hr = options.composition ? factory->CreateSwapChainForComposition(queue, &desc, nullptr, &swapChain1)
                                         : factory->CreateSwapChainForHwnd(queue, window, &desc, nullptr, nullptr, &swapChain1);
        factory->Release();
        if (FAILED(hr))
            return false;
        swapChain1->QueryInterface(IID_PPV_ARGS(&swapChain));
        swapChain1->Release();
        if (options.composition && !composition.Show(window, swapChain))
            return false;
        // As an HDR game does: the overlay must then draw its colors with the PQ curve.
        hdr10 = options.format == "hdr10";
        if (hdr10 && FAILED(swapChain->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)))
            return false;

        D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heapDesc.NumDescriptors = kBuffers;
        device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&heap));
        CreateTargets();
        device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator));
        device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr, IID_PPV_ARGS(&commandList));
        commandList->Close();
        device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
        fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        return true;
    }

    void CreateTargets() {
        D3D12_CPU_DESCRIPTOR_HANDLE handle = heap->GetCPUDescriptorHandleForHeapStart();
        UINT increment = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        for (UINT i = 0; i < kBuffers; ++i) {
            swapChain->GetBuffer(i, IID_PPV_ARGS(&buffers[i]));
            device->CreateRenderTargetView(buffers[i], nullptr, handle);
            targets[i] = handle;
            handle.ptr += increment;
        }
    }

    void WaitForGpu() {
        if (fence->GetCompletedValue() < fenceValue) {
            fence->SetEventOnCompletion(fenceValue, fenceEvent);
            WaitForSingleObject(fenceEvent, INFINITE);
        }
    }

    bool Resize(int width, int height) override {
        WaitForGpu();
        for (ID3D12Resource*& buffer : buffers)
            Release(buffer);
        if (FAILED(swapChain->ResizeBuffers(kBuffers, width, height, DXGI_FORMAT_UNKNOWN, 0)))
            return false;
        CreateTargets();
        return true;
    }

    bool Fullscreen(bool on) override { return DxgiFullscreen(swapChain, on) && Resize(0, 0); }

    bool TurnHdrOff() override {
        if (!hdr10)
            return false;
        hdr10 = false;
        return SUCCEEDED(swapChain->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709));
    }

    // The mingw-w64 headers of Ubuntu do not declare ID3D12Device5.
    bool RemoveDevice() override {
#ifdef __ID3D12Device5_INTERFACE_DEFINED__
        ID3D12Device5* device5 = nullptr;
        if (FAILED(device->QueryInterface(IID_PPV_ARGS(&device5))))
            return false;
        device5->RemoveDevice();
        device5->Release();
        return true;
#else
        return false;
#endif
    }

    void Frame() override {
        // With a latency, the previous frame may still be in flight.
        if (gate)
            WaitForGpu();
        UINT index = swapChain->GetCurrentBackBufferIndex();
        allocator->Reset();
        commandList->Reset(allocator, nullptr);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = buffers[index];
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        commandList->ResourceBarrier(1, &barrier);
        commandList->ClearRenderTargetView(targets[index], ClearColor(), 0, nullptr);
        // Set again once the hook runs, as a game does when the player turns HDR on.
        if (hdr10 && ++framesSinceColorSpace == 60)
            swapChain->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        commandList->ResourceBarrier(1, &barrier);
        commandList->Close();
        ID3D12CommandList* lists[] = {commandList};
        if (gate)
            gate->Hold(queue);
        queue->ExecuteCommandLists(1, lists);
        if (decoyQueue) {
            ID3D12CommandList* decoyLists[] = {decoyList};
            decoyQueue->ExecuteCommandLists(1, decoyLists);
        }
        swapChain->Present(g_syncInterval, 0);
        queue->Signal(fence, ++fenceValue);
        if (!gate)
            WaitForGpu();
    }

    int ValidationErrors() const override { return DebugErrors<ID3D12InfoQueue, D3D12_MESSAGE>(device); }

    ~D3D12Host() override {
        if (fence && fenceEvent)
            WaitForGpu();
        Release(decoyList);
        Release(decoyAllocator);
        Release(decoyQueue);
        Release(decoyDevice);
        if (fenceEvent)
            CloseHandle(fenceEvent);
        Release(fence);
        Release(commandList);
        Release(allocator);
        for (ID3D12Resource*& buffer : buffers)
            Release(buffer);
        Release(heap);
        Release(swapChain);
        Release(queue);
        Release(device);
    }
};

// OpenGL -----------------------------------------------------------------

struct OpenGLHost : Host {
    HWND window = nullptr;
    HDC hdc = nullptr;
    HGLRC context = nullptr;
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

    bool Init(HWND hwnd, const Options& options) override {
        constexpr GLenum kFramebufferSrgb = 0x8DB9;
        if (options.format == "float")
            return false;
        window = hwnd;
        hdc = GetDC(window);
        PIXELFORMATDESCRIPTOR pfd{};
        pfd.nSize = sizeof(pfd);
        pfd.nVersion = 1;
        pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        pfd.iPixelType = PFD_TYPE_RGBA;
        pfd.cColorBits = 32;
        int format = ChoosePixelFormat(hdc, &pfd);
        if (!format || !SetPixelFormat(hdc, format, &pfd))
            return false;
        context = wglCreateContext(hdc);
        if (!context || !wglMakeCurrent(hdc, context))
            return false;
        if (options.benchFrames > 0) {
            using SwapIntervalFn = BOOL(WINAPI*)(int);
            if (auto swapInterval = reinterpret_cast<SwapIntervalFn>(reinterpret_cast<void*>(wglGetProcAddress("wglSwapIntervalEXT"))))
                swapInterval(0);
        }
        const char* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
        if (options.format == "srgb")
            glEnable(kFramebufferSrgb);
        if (!version || version[0] < '3')
            return false;
        return !options.boundFramebuffer || CreateOffscreenTarget([](const char* name) { return reinterpret_cast<void*>(wglGetProcAddress(name)); });
    }

    bool Resize(int width, int height) override {
        glViewport(0, 0, width, height);
        return true;
    }

    void Frame() override {
        BindForSwap(false);
        glClearColor(ClearColor()[0], ClearColor()[1], ClearColor()[2], ClearColor()[3]);
        glClear(GL_COLOR_BUFFER_BIT);
        BindForSwap(true);
        SwapBuffers(hdc);
    }

    bool RecreateContext() override {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(context);
        context = wglCreateContext(hdc);
        if (!context || !wglMakeCurrent(hdc, context))
            return false;
        CreateTextures();
        return true;
    }

    ~OpenGLHost() override {
        wglMakeCurrent(nullptr, nullptr);
        if (context)
            wglDeleteContext(context);
        if (hdc)
            ReleaseDC(window, hdc);
    }
};

// Driver -----------------------------------------------------------------

// Opaque color drawn by the test menu and checked on screen: it must come out
// unchanged whatever the format of the back buffer.
constexpr uint8_t kProbe[3] = {200, 100, 50};
constexpr int kProbeX = 650;
constexpr int kProbeY = 500;
ImTextureData* g_texture = nullptr;
// Textures of the textures scenario. The last one, of the probe color, is
// drawn on the probe.
std::vector<ImTextureData*> g_textures;
bool g_setupCalled = false;
// Set by the fault scenario.
const char* g_fault = nullptr;
// Set by the slow frame scenario: the next frame of the menu lasts that long.
std::atomic<DWORD> g_slowFrameMs{0};

void FaultWhileDrawing(const ImDrawList*, const ImDrawCmd*) {
    volatile int* volatile address = nullptr;
    *address = 1;
}

// Clicks on the button of the menu, and its center, for the remote control.
std::atomic<int> g_buttonClicks{0};
std::atomic<int> g_buttonX{0};
std::atomic<int> g_buttonY{0};

void DrawTestMenu() {
    if (DWORD ms = g_slowFrameMs.exchange(0))
        Sleep(ms);
    if (!uih::IsMenuOpen())
        return;
    if (g_fault && strcmp(g_fault, "exception") == 0)
        throw std::runtime_error("menu");
    // In the backend, while it draws the overlay.
    if (g_fault && strcmp(g_fault, "draw") == 0)
        ImGui::GetForegroundDrawList()->AddCallback(FaultWhileDrawing, nullptr);
    else if (g_fault) {
        volatile int* volatile address = nullptr;
        *address = 1;
    }
    ImDrawList* foreground = ImGui::GetForegroundDrawList();
    ImVec2 probeMin(kProbeX - 50.0f, kProbeY - 50.0f);
    ImVec2 probeMax(kProbeX + 50.0f, kProbeY + 50.0f);
    if (g_textures.empty()) {
        foreground->AddRectFilled(probeMin, probeMax, IM_COL32(kProbe[0], kProbe[1], kProbe[2], 255));
    } else {
        for (size_t i = 0; i + 1 < g_textures.size(); ++i)
            foreground->AddImage(g_textures[i]->GetTexRef(), ImVec2(0, 0), ImVec2(1, 1));
        foreground->AddImage(g_textures.back()->GetTexRef(), probeMin, probeMax);
    }
    ImGui::SetNextWindowPos(ImVec2(50, 50));
    ImGui::SetNextWindowSize(ImVec2(500, 400));
    ImGui::Begin("uih host", nullptr, ImGuiWindowFlags_NoResize);
    ImGui::Text("Backend: %s", uih::BackendName(uih::ActiveBackend()));
    ImGui::Image(g_texture->GetTexRef(), ImVec2(64, 64));
    // Created and drawn in the same frame, as menus often do. Refused when
    // the textures scenario reached the limit.
    static ImTextureData* late = [] {
        std::vector<uint32_t> pixels(16 * 16, IM_COL32(50, 200, 100, 255));
        return uih::CreateTexture(pixels.data(), 16, 16);
    }();
    if (late) {
        ImGui::SameLine();
        ImGui::Image(late->GetTexRef(), ImVec2(64, 64));
    }
    if (ImGui::Button("Button", ImVec2(400, 200)))
        ++g_buttonClicks;
    ImVec2 itemMin = ImGui::GetItemRectMin();
    ImVec2 itemMax = ImGui::GetItemRectMax();
    g_buttonX = static_cast<int>((itemMin.x + itemMax.x) * 0.5f);
    g_buttonY = static_cast<int>((itemMin.y + itemMax.y) * 0.5f);
    ImGui::End();
    // Beside the window of the host, away from the points the remote control clicks.
    if (uih::AIAdvancedFeaturesEnabled()) {
        ImGui::SetNextWindowPos(ImVec2(560, 50));
        ImGui::SetNextWindowSize(ImVec2(230, 300));
        uih::DrawAIAdvancedFeatures();
    }
}

struct Capture {
    int overlayPixels = 0;
    uint8_t probe[3] = {};
    int width = 0;
    int height = 0;
    // Top-down BGRA rows.
    std::vector<uint8_t> pixels;
};

// Writes the capture next to the test, for the CI to keep when a check fails.
void SaveCapture(const Capture& capture, const std::string& name) {
    BITMAPINFOHEADER header{};
    header.biSize = sizeof(header);
    header.biWidth = capture.width;
    header.biHeight = -capture.height;
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    BITMAPFILEHEADER file{};
    file.bfType = 0x4D42;
    file.bfOffBits = sizeof(file) + sizeof(header);
    file.bfSize = file.bfOffBits + static_cast<DWORD>(capture.pixels.size());
    std::string path = "capture-" + name + ".bmp";
    FILE* out = nullptr;
    if (fopen_s(&out, path.c_str(), "wb") == 0 && out) {
        fwrite(&file, sizeof(file), 1, out);
        fwrite(&header, sizeof(header), 1, out);
        fwrite(capture.pixels.data(), 1, capture.pixels.size(), out);
        fclose(out);
        printf("capture saved to %s\n", path.c_str());
    }
}

Capture CaptureWindow(HWND window) {
    RECT rect{};
    GetClientRect(window, &rect);
    POINT origin{};
    ClientToScreen(window, &origin);
    int width = rect.right - rect.left;
    int height = rect.bottom - rect.top;

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ previous = SelectObject(memory, bitmap);
    BitBlt(memory, 0, 0, width, height, screen, origin.x, origin.y, SRCCOPY | CAPTUREBLT);

    Capture capture;
    const uint8_t* pixels = static_cast<const uint8_t*>(bits);
    for (int i = 0; i < width * height; ++i) {
        const uint8_t* p = pixels + i * 4;
        if (abs(p[2] - 26) > 12 || abs(p[1] - 51) > 12 || abs(p[0] - 77) > 12)
            ++capture.overlayPixels;
    }
    if (kProbeX < width && kProbeY < height) {
        const uint8_t* p = pixels + (kProbeY * width + kProbeX) * 4;
        capture.probe[0] = p[2];
        capture.probe[1] = p[1];
        capture.probe[2] = p[0];
    }
    capture.width = width;
    capture.height = height;
    capture.pixels.assign(pixels, pixels + static_cast<size_t>(width) * height * 4);
    SelectObject(memory, previous);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return capture;
}

bool ProbeMatches(const Capture& capture) {
    printf("probe color %d %d %d, expected %d %d %d\n", capture.probe[0], capture.probe[1], capture.probe[2], kProbe[0], kProbe[1], kProbe[2]);
    for (int i = 0; i < 3; ++i)
        if (abs(capture.probe[i] - kProbe[i]) > 8)
            return false;
    return true;
}

uih::Backend ExpectedBackend(const std::string& api) {
    if (api == "d3d9" || api == "d3d9ex") return uih::Backend::D3D9;
    if (api == "d3d10") return uih::Backend::D3D10;
    if (api == "d3d11") return uih::Backend::D3D11;
    if (api == "d3d12") return uih::Backend::D3D12;
    if (api == "vulkan") return uih::Backend::Vulkan;
    if (api == "opengl") return uih::Backend::OpenGL;
    return uih::Backend::None;
}

std::unique_ptr<Host> CreateHost(const std::string& api) {
    if (api == "d3d9") return std::make_unique<D3D9Host>(false);
    if (api == "d3d9ex") return std::make_unique<D3D9Host>(true);
    if (api == "d3d10") return std::make_unique<D3D10Host>();
    if (api == "d3d11") return std::make_unique<D3D11Host>();
    if (api == "d3d12") return std::make_unique<D3D12Host>();
    if (api == "vulkan") return CreateVulkanHost();
    if (api == "opengl") return std::make_unique<OpenGLHost>();
    return nullptr;
}

// False with --bench, which measures frames as fast as they go.
bool g_pace = true;

// Paces the host at about 60 frames per second, so that frame counts are durations.
void Pace() {
    if (!g_pace)
        return;
    static ULONGLONG next = 0;
    ULONGLONG now = GetTickCount64();
    if (next > now)
        Sleep(static_cast<DWORD>(next - now));
    next = (next > now ? next : now) + 16;
}

void PumpMessages() {
    Pace();
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

// Unique to the process: tests run in parallel.
std::string RemotePipe() { return "uih-host-" + std::to_string(GetCurrentProcessId()); }

std::wstring RemotePipePath() { return L"\\\\.\\pipe\\uih-host-" + std::to_wstring(GetCurrentProcessId()); }

// tests/c_api.c, compiled as C.
extern "C" const char* uih_test_check_c_api(void);
extern "C" void uih_test_start_c_api(void (*render)(void), void (*setup)(void), float scale, const char* pipe, bool memory, bool advanced);
extern "C" bool uih_test_register_c_tools(void (*ran)(void));

void StartHook(const Options& options) {
    std::string pipe = RemotePipe();
    if (options.cApi) {
        if (options.remote && !uih_test_register_c_tools([] { g_toolFrame = ImGui::GetCurrentContext() ? ImGui::GetFrameCount() : -1; }))
            printf("uih_register_tool() refused a valid tool or accepted an invalid one: the remote scenario fails\n");
        g_hookStarted = true;
        uih_test_start_c_api(DrawTestMenu, [] { g_setupCalled = true; }, options.scale, options.remote ? pipe.c_str() : nullptr,
                             options.remoteMemory, options.remoteAdvanced);
        return;
    }
    uih::Config config;
    config.scale = options.scale;
    config.remoteControl = options.remote;
    config.remoteMemory = options.remoteMemory;
    config.aiAdvancedFeatures = options.remoteAdvanced;
    config.remotePipe = pipe.c_str();
    config.render = DrawTestMenu;
    config.setup = [] { g_setupCalled = true; };
    config.debugLog = true;
    if (options.remote && !RegisterTestTools())
        printf("uih::RegisterTool() refused a valid tool or accepted an invalid one: the remote scenario fails\n");
    g_hookStarted = true;
    uih::Start(config);
}

int Fail(const char* message) {
    printf("FAIL: %s\n", message);
    return 1;
}

int Skip(const char* message) {
    printf("SKIP: %s\n", message);
    return kSkip;
}

// A client of the remote control, as remote/uih_mcp.py is.
class RemoteClient {
public:
    ~RemoteClient() {
        if (pipe_ != INVALID_HANDLE_VALUE)
            CloseHandle(pipe_);
    }

    // Waits for the server, which opens the pipe again after each client.
    bool Open() {
        for (int attempt = 0; attempt < 40 && pipe_ == INVALID_HANDLE_VALUE; ++attempt) {
            pipe_ = CreateFileW(RemotePipePath().c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (pipe_ == INVALID_HANDLE_VALUE)
                Sleep(50);
        }
        return pipe_ != INVALID_HANDLE_VALUE;
    }

    // Sends one command and returns the line that answers it.
    std::string Request(const std::string& command) {
        std::string line = command + "\n";
        DWORD written = 0;
        if (!WriteFile(pipe_, line.data(), static_cast<DWORD>(line.size()), &written, nullptr))
            return "";
        std::string answer;
        char c = 0;
        DWORD read = 0;
        while (ReadFile(pipe_, &c, 1, &read, nullptr) && read == 1 && c != '\n')
            answer += c;
        return answer;
    }

    bool Read(uint8_t* data, size_t size) {
        while (size > 0) {
            DWORD read = 0;
            if (!ReadFile(pipe_, data, static_cast<DWORD>(size), &read, nullptr) || read == 0)
                return false;
            data += read;
            size -= read;
        }
        return true;
    }

private:
    HANDLE pipe_ = INVALID_HANDLE_VALUE;
};

// Keys the remote control pressed in the host window, and right clicks at
// kRemoteClick.
std::atomic<int> g_remoteKeyDowns{0};
std::atomic<int> g_remoteKeyUps{0};
std::atomic<int> g_remoteClickDowns{0};
std::atomic<int> g_remoteClickUps{0};
constexpr int kRemoteClick[2] = {100, 120};
// The text typed, the moves to kRemoteMove, and the drag from kDragFrom to
// kDragTo with the left button, by the advanced commands.
std::string g_remoteTyped;
std::atomic<int> g_remoteMoves{0};
std::atomic<int> g_remoteDragDowns{0};
std::atomic<int> g_remoteDragMoves{0};
std::atomic<int> g_remoteDragUps{0};
constexpr int kRemoteMove[2] = {150, 160};
constexpr int kDragFrom[2] = {200, 200};
constexpr int kDragTo[2] = {300, 250};
WNDPROC g_remoteHostProc = nullptr;

LRESULT CALLBACK CountRemoteKeys(HWND window, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto at = [&](const int (&point)[2]) { return static_cast<short>(LOWORD(lParam)) == point[0] && static_cast<short>(HIWORD(lParam)) == point[1]; };
    bool atClick = at(kRemoteClick);
    if (msg == WM_CHAR)
        g_remoteTyped += static_cast<char>(wParam);
    else if (msg == WM_MOUSEMOVE && (wParam & MK_LBUTTON))
        ++g_remoteDragMoves;
    else if (msg == WM_MOUSEMOVE && at(kRemoteMove))
        ++g_remoteMoves;
    else if (msg == WM_LBUTTONDOWN && at(kDragFrom))
        ++g_remoteDragDowns;
    else if (msg == WM_LBUTTONUP && at(kDragTo))
        ++g_remoteDragUps;
    else if (wParam == 'U' && msg == WM_KEYDOWN)
        ++g_remoteKeyDowns;
    else if (wParam == 'U' && msg == WM_KEYUP)
        ++g_remoteKeyUps;
    else if (msg == WM_RBUTTONDOWN && atClick)
        ++g_remoteClickDowns;
    else if (msg == WM_RBUTTONUP && atClick)
        ++g_remoteClickUps;
    return CallWindowProcW(g_remoteHostProc, window, msg, wParam, lParam);
}

// Runs `work` on another thread while `frame` renders.
template <typename Work, typename Frame>
void WhileRendering(Work&& work, Frame&& frame) {
    std::atomic<bool> finished{false};
    std::thread thread([&] {
        work();
        finished = true;
    });
    while (!finished)
        frame();
    thread.join();
}

// QueryPerformanceCounter() in milliseconds, called from code generated at run
// time: the hook keeps real time for the host's module, which it is part of,
// and scales the calls of the game's code.
int64_t GameMs() {
    using QueryFn = BOOL(WINAPI*)(LARGE_INTEGER*);
    static const QueryFn query = [] {
        void* target = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "QueryPerformanceCounter"));
        auto* code = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
#ifdef _WIN64
        // sub rsp, 28h; mov rax, target; call rax; add rsp, 28h; ret
        const uint8_t head[] = {0x48, 0x83, 0xEC, 0x28, 0x48, 0xB8};
        const uint8_t tail[] = {0xFF, 0xD0, 0x48, 0x83, 0xC4, 0x28, 0xC3};
#else
        // push [esp+4]; mov eax, target; call eax; ret 4
        const uint8_t head[] = {0xFF, 0x74, 0x24, 0x04, 0xB8};
        const uint8_t tail[] = {0xFF, 0xD0, 0xC2, 0x04, 0x00};
#endif
        memcpy(code, head, sizeof(head));
        memcpy(code + sizeof(head), &target, sizeof(target));
        memcpy(code + sizeof(head) + sizeof(target), tail, sizeof(tail));
        FlushInstructionCache(GetCurrentProcess(), code, 64);
        return reinterpret_cast<QueryFn>(code);
    }();
    LARGE_INTEGER counter{};
    LARGE_INTEGER frequency{};
    query(&counter);
    QueryPerformanceFrequency(&frequency);
    return counter.QuadPart * 1000 / frequency.QuadPart;
}

// The fake Unity runtime, and the thread that pumps the messages of the host window.
FakeEngine g_engine;
bool g_engineLoaded = false;
uint64_t g_engineThread = 0;
RealMono g_mono;
bool g_monoLoaded = false;
FakeUnreal g_unreal;
std::string g_sdkCopy;

// The test of tests/sdk, a library built against the SDK of the fake game:
// it runs on a thread of its own while the window renders, and calls the
// functions of the game through uesdk::GameThread, on the window's thread.
template <typename Frame>
int SdkScenario(const std::string& path, Frame&& frame) {
    // Not built when the test that dumps its SDK did not run.
    if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        return Skip("the library of the SDK was not built: the test that dumps the SDK did not run");
    std::string report;
    int failed = -1;
    WhileRendering(
        [&] {
            HMODULE library = LoadLibraryA(path.c_str());
            auto test = library ? reinterpret_cast<int (*)(char*, int)>(GetProcAddress(library, "uih_sdk_test")) : nullptr;
            if (!test) {
                report = "the library or its uih_sdk_test() did not load";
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
    printf("the last call of ProcessEvent ran on thread %llu, the window's %llu\n", static_cast<unsigned long long>(FakeUnrealCallThread()),
           static_cast<unsigned long long>(g_unreal.mainThread));
    if (FakeUnrealCallThread() != g_unreal.mainThread)
        return Fail("uesdk::GameThread did not call the functions on the thread of the window");
    return 0;
}

// The commands of remote/uih_mcp.py while the menu is open: the screenshot
// shows the game without the overlay, the message is drawn, and the keys reach
// the window once the menu is closed.
template <typename Frame>
int RemoteScenario(HWND window, bool memory, bool advanced, Frame&& frame) {
    std::string info;
    std::string screenshot;
    std::string text;
    std::string unknownKey;
    std::string memoryFailure;
    std::string advancedFailure;
    std::string toolsFailure;
    std::string engineFailure;
    std::string click;
    std::string outside;
    std::vector<uint8_t> rgb;
    int clicksBefore = g_buttonClicks;
    // A window always on top, as other programs have, covers the button: the
    // click must reach the menu all the same, also while the game has the focus.
    POINT button{g_buttonX, g_buttonY};
    ClientToScreen(window, &button);
    HWND cover = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"EDIT", L"", WS_POPUP, button.x - 50, button.y - 50, 100, 100, nullptr, nullptr,
                                 nullptr, nullptr);
    ShowWindow(cover, SW_SHOWNOACTIVATE);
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
            toolsFailure = CheckRemoteTools(client, [] { return ImGui::GetFrameCount(); });
            if (g_engineLoaded)
                engineFailure = CheckRemoteEngine(client, g_engine, advanced, g_engineThread);
            else if (g_monoLoaded)
                engineFailure = CheckRealMono(client, g_mono, advanced);
            else if (g_unreal.generation)
                engineFailure = CheckRemoteUnreal(client, g_unreal, advanced, g_sdkCopy);
            else if (client.Request("engine info") != (memory ? "ok none" : "error memory access is off: set config.remoteMemory in example/config.cpp and rebuild the library"))
                engineFailure = "engine info answers without a Unity runtime, or while remoteMemory is off";
            if (memory)
                memoryFailure = CheckRemoteMemory(client);
            else if (client.Request("read 1000 4").rfind("error memory access is off", 0) != 0)
                memoryFailure = "the memory commands answer while remoteMemory is off";
            if (advanced) {
                advancedFailure = CheckRemoteAdvanced(client);
                if (advancedFailure.empty())
                    advancedFailure = CheckRemoteTime(client, GameMs);
                // GetAsyncKeyState() starts with the jump to a hook of the overlay.
                if (advancedFailure.empty())
                    advancedFailure = CheckRemoteCode(
                        client, reinterpret_cast<const void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetAsyncKeyState")), "GetAsyncKeyState",
                        "this is a hook of the overlay");
            } else if (client.Request("wait 100").rfind("error the advanced features are off", 0) != 0 ||
                     client.Request("type x").rfind("error the advanced features are off", 0) != 0 ||
                     client.Request("chat poll").rfind("error the advanced features are off", 0) != 0 ||
                     (memory && client.Request("pointer 1000").rfind("error the advanced features are off", 0) != 0) ||
                     (memory && client.Request("disasm 1000").rfind("error the advanced features are off", 0) != 0))
                advancedFailure = "the advanced commands answer while aiAdvancedFeatures is off";
            click = client.Request("click " + std::to_string(g_buttonX) + " " + std::to_string(g_buttonY) + " left 100");
            outside = client.Request("click 800 10");
            // Last: chat say replaces the message with one of a few seconds.
            text = client.Request("text 60 hello\\nworld");
        },
        frame);
    for (ULONGLONG start = GetTickCount64(); GetTickCount64() - start < 1000 && g_buttonClicks == clicksBefore;)
        frame();
    for (int i = 0; i < 10; ++i)
        frame();
    DestroyWindow(cover);
    printf("click on the button of the menu at %d,%d under another window: %s, %d clicks\nclick outside: %s\n", g_buttonX.load(), g_buttonY.load(), click.c_str(),
           g_buttonClicks - clicksBefore, outside.c_str());
    if (click.rfind("ok ", 0) != 0 || g_buttonClicks == clicksBefore)
        return Fail("the click of the remote control did not reach the menu");
    if (outside.rfind("error the point is outside the game window", 0) != 0)
        return Fail("the remote control clicked outside the game window");
    printf("info: %s\nscreenshot: %s\ntext: %s\nunknown key: %s\n", info.c_str(), screenshot.c_str(), text.c_str(), unknownKey.c_str());
    if (info.rfind("ok ", 0) != 0 || info.find(" 800x600 ") == std::string::npos || info.find("menu=1") == std::string::npos)
        return Fail("the remote control does not describe the game");
    if (rgb.empty())
        return Fail("the remote control did not send the screenshot");
    // The menu covers the probe in the frame of the game.
    const uint8_t* probe = rgb.data() + (static_cast<size_t>(kProbeY / 2) * 400 + kProbeX / 2) * 3;
    for (int i = 0; i < 3; ++i)
        if (abs(probe[i] - static_cast<int>(kClear[i] * 255.0f + 0.5f)) > 3)
            return Fail("the screenshot does not show the frame of the game alone");
    if (text != "ok" || unknownKey.rfind("error unknown key nokey", 0) != 0)
        return Fail("the remote control does not answer its commands");
    if (!memoryFailure.empty())
        return Fail(memoryFailure.c_str());
    if (!advancedFailure.empty())
        return Fail(advancedFailure.c_str());
    if (!toolsFailure.empty())
        return Fail(toolsFailure.c_str());
    if (!engineFailure.empty())
        return Fail(engineFailure.c_str());
    for (int i = 0; i < 3; ++i)
        frame();
    ImGuiWindow* message = ImGui::FindWindowByName("##uih_remote_message");
    if (!message || !message->Active)
        return Fail("the message of the assistant is not drawn");
    ImGuiWindow* panel = ImGui::FindWindowByName("AI Advanced Features");
    if (advanced != (panel && panel->Active))
        return Fail(advanced ? "the AI Advanced Features window is not drawn" : "the AI Advanced Features window is drawn while aiAdvancedFeatures is off");

    uih::SetMenuOpen(false);
    std::string key;
    std::string rightClick;
    WhileRendering(
        [&] {
            RemoteClient client;
            if (client.Open()) {
                key = client.Request("key u 100");
                rightClick = client.Request("click " + std::to_string(kRemoteClick[0]) + " " + std::to_string(kRemoteClick[1]) + " right 50");
            }
        },
        frame);
    // SendInput goes through the input thread of the system.
    for (ULONGLONG start = GetTickCount64(); GetTickCount64() - start < 1000;) {
        frame();
        if (g_remoteKeyUps > 0 && g_remoteClickUps > 0)
            break;
    }
    for (int i = 0; i < 10; ++i)
        frame();
    printf("key: %s, %d down, %d up\nright click: %s, %d down, %d up\n", key.c_str(), g_remoteKeyDowns.load(), g_remoteKeyUps.load(),
           rightClick.c_str(), g_remoteClickDowns.load(), g_remoteClickUps.load());
    uih::SetMenuOpen(true);
    frame();
    if (key.rfind("ok ", 0) != 0 || g_remoteKeyDowns == 0 || g_remoteKeyUps == 0)
        return Fail("the keys of the remote control did not reach the window");
    if (rightClick.rfind("ok ", 0) != 0 || g_remoteClickDowns == 0 || g_remoteClickUps == 0)
        return Fail("the clicks of the remote control did not reach the window");

    if (advanced) {
        // Typing, a move and a drag, with the menu closed so the window gets them.
        uih::SetMenuOpen(false);
        g_remoteTyped.clear();
        std::string typed;
        std::string moved;
        std::string dragged;
        WhileRendering(
            [&] {
                RemoteClient client;
                if (client.Open()) {
                    typed = client.Request("type Hi!");
                    moved = client.Request("move " + std::to_string(kRemoteMove[0]) + " " + std::to_string(kRemoteMove[1]));
                    dragged = client.Request("drag " + std::to_string(kDragFrom[0]) + " " + std::to_string(kDragFrom[1]) + " " + std::to_string(kDragTo[0]) +
                                             " " + std::to_string(kDragTo[1]) + " left 200");
                }
            },
            frame);
        for (ULONGLONG start = GetTickCount64(); GetTickCount64() - start < 1000 && (g_remoteTyped != "Hi!" || g_remoteDragUps == 0);)
            frame();
        uih::SetMenuOpen(true);
        frame();
        printf("type: %s, the window got \"%s\"\nmove: %s, %d moves\ndrag: %s, %d down, %d moves, %d up\n", typed.c_str(), g_remoteTyped.c_str(),
               moved.c_str(), g_remoteMoves.load(), dragged.c_str(), g_remoteDragDowns.load(), g_remoteDragMoves.load(), g_remoteDragUps.load());
        if (typed.rfind("ok typed 3 characters", 0) != 0 || g_remoteTyped != "Hi!")
            return Fail("the text typed by the remote control did not reach the window");
        if (moved.rfind("ok ", 0) != 0 || g_remoteMoves == 0)
            return Fail("the pointer moved by the remote control did not reach the window");
        if (dragged.rfind("ok ", 0) != 0 || g_remoteDragDowns == 0 || g_remoteDragMoves < 3 || g_remoteDragUps == 0)
            return Fail("the drag of the remote control did not reach the window");
    }

    // Another window of the game has the focus: the keys and clicks still go
    // to the window of the overlay.
    HWND other = CreateWindowExW(0, L"STATIC", L"", WS_POPUP | WS_VISIBLE, 0, 0, 50, 50, nullptr, nullptr, nullptr, nullptr);
    SetForegroundWindow(other);
    uih::SetMenuOpen(false);
    int keyUps = g_remoteKeyUps;
    int clickUps = g_remoteClickUps;
    std::string otherKey;
    std::string otherClick;
    WhileRendering(
        [&] {
            RemoteClient client;
            if (client.Open()) {
                otherKey = client.Request("key u 50");
                otherClick = client.Request("click " + std::to_string(kRemoteClick[0]) + " " + std::to_string(kRemoteClick[1]) + " right 50");
            }
        },
        frame);
    for (ULONGLONG start = GetTickCount64(); GetTickCount64() - start < 1000 && (g_remoteKeyUps == keyUps || g_remoteClickUps == clickUps);)
        frame();
    DestroyWindow(other);
    uih::SetMenuOpen(true);
    frame();
    printf("another window focused: key %s, click %s\n", otherKey.c_str(), otherClick.c_str());
    if (otherKey.rfind("ok ", 0) != 0 || otherClick.rfind("ok ", 0) != 0 || g_remoteKeyUps == keyUps || g_remoteClickUps == clickUps)
        return Fail("the remote control did not reach the window of the overlay while another window of the game had the focus");
    return 0;
}

// The hooks are installed on a worker thread, which software drivers make
// slow: detection is bounded in time rather than in frames.
constexpr ULONGLONG kDetectionTimeoutMs = 30000;

bool WaitingForBackend(ULONGLONG start) {
    return uih::ActiveBackend() == uih::Backend::None && GetTickCount64() - start < kDetectionTimeoutMs;
}

// Without an exclusive mode, games change the display mode and cover the
// screen with a borderless window.
bool CoverDisplay(HWND window, bool on) {
    if (!on) {
        ChangeDisplaySettingsW(nullptr, 0);
        SetWindowLongPtrW(window, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPos(window, nullptr, 100, 100, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        return true;
    }
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    mode.dmPelsWidth = kFullscreen[0];
    mode.dmPelsHeight = kFullscreen[1];
    mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
    if (ChangeDisplaySettingsW(&mode, CDS_FULLSCREEN) != DISP_CHANGE_SUCCESSFUL)
        return false;
    SetWindowLongPtrW(window, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    SetWindowPos(window, HWND_TOP, 0, 0, kFullscreen[0], kFullscreen[1], SWP_FRAMECHANGED);
    return true;
}

void ResizeWindow(HWND window, int width, int height) {
    RECT rect{0, 0, width, height};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    SetWindowPos(window, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void HoldKey(int key, bool down) {
    keybd_event(static_cast<BYTE>(key), 0, down ? 0 : KEYEVENTF_KEYUP, 0);
}

// Windows only lets the foreground process hand the focus over; a key press
// lifts that restriction when the plain request is refused.
void BringToFront(HWND window) {
    SetForegroundWindow(window);
    if (GetForegroundWindow() == window)
        return;
    HoldKey(VK_MENU, true);
    HoldKey(VK_MENU, false);
    SetForegroundWindow(window);
}

// Real key presses: only sent while the host window has the focus.
bool PressKey(HWND window, int key) {
    if (GetForegroundWindow() != window)
        return false;
    HoldKey(key, true);
    return true;
}

// Procedure the host installs over the one of the overlay, as overlays and
// engines that subclass the window late do. It calls the overlay's.
WNDPROC g_previousProc = nullptr;
int g_subclassMessages = 0;

LRESULT CALLBACK HostSubclass(HWND window, UINT msg, WPARAM wParam, LPARAM lParam) {
    ++g_subclassMessages;
    return CallWindowProcW(g_previousProc, window, msg, wParam, lParam);
}

void SubclassWindow(HWND window) {
    g_previousProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(HostSubclass)));
}

// True when a message goes through the procedures of the window and back.
bool ProcedureChainWorks(HWND window) {
    int messages = g_subclassMessages;
    SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(10, 10));
    return g_subclassMessages == messages + 1;
}

// Loads a library, opens its menu and renders until the window is closed:
// a quick look at a menu without a game. Like a game, the host resizes its
// back buffers with the window, so nothing is stretched.
int RunPreviewMode(HWND window, Host& host, const Options& options) {
    std::wstring path(options.preview.begin(), options.preview.end());
    if (!LoadLibraryW(path.c_str()))
        return Fail("LoadLibrary failed");
    BringToFront(window);
    RECT size{0, 0, kWidth, kHeight};
    for (int frame = 0; IsWindow(window); ++frame) {
        if (frame == 60 && PressKey(window, options.menuKey ? options.menuKey : VK_INSERT))
            HoldKey(options.menuKey ? options.menuKey : VK_INSERT, false);
        PumpMessages();
        if (!IsWindow(window))
            break;
        RECT client{};
        GetClientRect(window, &client);
        // A minimized window has no size: the back buffers keep theirs.
        if (client.right > 0 && client.bottom > 0 && (client.right != size.right || client.bottom != size.bottom)) {
            size = client;
            host.Resize(client.right, client.bottom);
        }
        host.Frame();
    }
    return 0;
}

// Loads the example DLL like an injector would and drives it with its hotkeys:
// INSERT opens the menu, F11 removes the overlay. A DLL named dinput8.dll is
// loaded the way a game loads a proxy: F11 only removes the overlay, and
// INSERT brings it back. Otherwise F11 unloads the DLL, and --reload injects
// it again.
// With --resubclass, the host subclasses the window after the overlay: F11
// unloads the DLL all the same, and the host's procedure still reaches the
// window's own through what the DLL left.
int RunDllMode(HWND window, Host& host, const Options& options) {
    const int menuKey = options.menuKey ? options.menuKey : VK_INSERT;
    const int unloadKey = options.unloadKey ? options.unloadKey : VK_F11;
    const int visible = kWidth * kHeight / 100;
    std::wstring path(options.dll.begin(), options.dll.end());
    size_t separator = path.find_last_of(L"\\/");
    std::wstring name = separator == std::wstring::npos ? path : path.substr(separator + 1);
    const bool proxy = _wcsicmp(name.c_str(), L"dinput8.dll") == 0;
    auto run = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) {
            PumpMessages();
            host.Frame();
        }
    };
    auto overlayPixels = [&] { return CaptureWindow(window).overlayPixels; };

    run(options.injectAt);
    HMODULE module = nullptr;
    for (int cycle = 0; cycle < (options.reload ? 2 : 1); ++cycle) {
        if (cycle == 0 || !proxy) {
            module = LoadLibraryW(path.c_str());
            if (!module)
                return Fail("LoadLibrary failed");
        }
        if (proxy && cycle == 0) {
            // The game's first call makes the DLL pin itself.
            using DirectInput8CreateFn = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, void**, void*);
            auto create = reinterpret_cast<DirectInput8CreateFn>(reinterpret_cast<void*>(GetProcAddress(module, "DirectInput8Create")));
            IUnknown* directInput = nullptr;
            if (!create || FAILED(create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W, reinterpret_cast<void**>(&directInput), nullptr)))
                return Fail("DirectInput8Create was not forwarded");
            directInput->Release();
        }
        BringToFront(window);

        // The hooks are installed on a thread of the DLL: INSERT is pressed
        // again only when the overlay did not show up within a few seconds.
        int pixels = 0;
        for (ULONGLONG start = GetTickCount64(); pixels < visible && GetTickCount64() - start < kDetectionTimeoutMs;) {
            if (!PressKey(window, menuKey))
                return Skip("the host window does not have the focus");
            run(5);
            HoldKey(menuKey, false);
            for (int wait = 0; wait < 12 && pixels < visible; ++wait) {
                run(15);
                pixels = overlayPixels();
            }
        }
        printf("cycle %d: %d overlay pixels captured\n", cycle + 1, pixels);
        if (pixels < visible)
            return Fail("overlay is not visible on screen");

        // Once: the host's procedure calls the procedure it replaced, the DLL's of the first cycle.
        if (options.resubclass && cycle == 0)
            SubclassWindow(window);
        if (!PressKey(window, unloadKey))
            return Skip("the host window lost the focus");
        run(5);
        HoldKey(unloadKey, false);
        if (proxy) {
            for (ULONGLONG start = GetTickCount64(); pixels >= visible && GetTickCount64() - start < 10000;) {
                run(15);
                pixels = overlayPixels();
            }
            printf("cycle %d: %d overlay pixels after the unload key\n", cycle + 1, pixels);
            if (pixels >= visible)
                return Fail("overlay is still visible after the unload key");
        } else {
            for (ULONGLONG start = GetTickCount64(); GetModuleHandleW(name.c_str()) && GetTickCount64() - start < 10000;)
                run(1);
            if (GetModuleHandleW(name.c_str()))
                return Fail("DLL did not unload");
            run(30);
            if (options.resubclass && !ProcedureChainWorks(window))
                return Fail("the procedures of the window no longer chain");
        }
    }
    printf("PASS: %s via %s\n", options.api.c_str(), options.dll.c_str());
    return 0;
}

// Uses the library in-process without a module to free: F11 removes the
// overlay and INSERT brings it back, twice.
// Median, mean and 99th percentile of frame times, in milliseconds.
struct FrameTimes {
    double median = 0;
    double mean = 0;
    double p99 = 0;
};

FrameTimes MeasureFrames(Host& host, int frames) {
    LARGE_INTEGER frequency;
    LARGE_INTEGER previous;
    QueryPerformanceFrequency(&frequency);
    std::vector<double> times;
    times.reserve(frames);
    QueryPerformanceCounter(&previous);
    for (int frame = 0; frame < frames; ++frame) {
        PumpMessages();
        host.Frame();
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        times.push_back(1000.0 * static_cast<double>(now.QuadPart - previous.QuadPart) / static_cast<double>(frequency.QuadPart));
        previous = now;
    }
    FrameTimes result;
    if (times.empty())
        return result;
    for (double time : times)
        result.mean += time;
    result.mean /= static_cast<double>(times.size());
    std::sort(times.begin(), times.end());
    result.median = times[times.size() / 2];
    result.p99 = times[std::min(times.size() - 1, times.size() * 99 / 100)];
    return result;
}

// --bench N, vsync off: what the overlay adds to the time of a frame. The
// phases without it, before Start() and after Stop(), show the noise of the
// measure; the cost is compared with their mean.
int RunBenchMode(HWND window, Host& host, const Options& options) {
    const int frames = options.benchFrames;
    MeasureFrames(host, 300);
    FrameTimes before = MeasureFrames(host, frames);
    StartHook(options);
    for (ULONGLONG start = GetTickCount64(); uih::ActiveBackend() == uih::Backend::None && GetTickCount64() - start < 10000;)
        MeasureFrames(host, 1);
    if (uih::ActiveBackend() == uih::Backend::None)
        return Fail("the overlay did not start");
    MeasureFrames(host, 300);
    FrameTimes closed = MeasureFrames(host, frames);
    uih::SetMenuOpen(true);
    MeasureFrames(host, 300);
    FrameTimes open = MeasureFrames(host, frames);
    uih::SetMenuOpen(false);
    uih::Stop();
    MeasureFrames(host, 300);
    FrameTimes after = MeasureFrames(host, frames);
    if (!IsWindow(window))
        return Fail("the window was closed");

    double base = (before.median + after.median) / 2;
    printf("bench %s, %d frames per phase, vsync off: median, mean and 99th percentile of a frame, in ms\n", options.api.c_str(), frames);
    auto line = [&](const char* phase, const FrameTimes& times, bool cost) {
        printf("  %-28s %8.3f %8.3f %8.3f", phase, times.median, times.mean, times.p99);
        if (cost)
            printf("   overlay: %+.3f ms, %.1f%% of a frame at 60 fps, %.1f%% at 144 fps", times.median - base,
                   100.0 * (times.median - base) / (1000.0 / 60), 100.0 * (times.median - base) / (1000.0 / 144));
        printf("\n");
    };
    line("without the overlay", before, false);
    line("overlay, menu closed", closed, true);
    line("overlay, menu open", open, true);
    line("without the overlay, again", after, false);
    printf("PASS: %s\n", options.api.c_str());
    return 0;
}

int RunRemoveMode(HWND window, Host& host) {
    const int visible = kWidth * kHeight / 100;
    auto run = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) {
            PumpMessages();
            host.Frame();
        }
    };
    auto waitFor = [&](auto condition) {
        for (ULONGLONG start = GetTickCount64(); !condition() && GetTickCount64() - start < kDetectionTimeoutMs;)
            run(1);
        return condition();
    };
    auto tap = [&](int key) {
        if (!PressKey(window, key))
            return false;
        run(5);
        HoldKey(key, false);
        return true;
    };

    StartHook(Options{});
    int result = 0;
    if (!waitFor([] { return uih::ActiveBackend() != uih::Backend::None; }))
        result = Fail("backend was not detected");
    BringToFront(window);
    run(30);
    for (int cycle = 0; cycle < 2 && result == 0; ++cycle) {
        if (!tap(VK_INSERT)) {
            result = Skip("the host window does not have the focus");
            break;
        }
        if (!waitFor([] { return uih::IsMenuOpen() && uih::ActiveBackend() != uih::Backend::None; })) {
            result = Fail(cycle ? "the menu key did not bring the overlay back" : "the menu did not open");
            break;
        }
        run(30);
        int pixels = CaptureWindow(window).overlayPixels;
        printf("cycle %d: %d overlay pixels with the menu open\n", cycle + 1, pixels);
        if (pixels < visible) {
            result = Fail("overlay is not visible on screen");
            break;
        }
        if (!tap(VK_F11)) {
            result = Skip("the host window lost the focus");
            break;
        }
        if (!waitFor([] { return uih::ActiveBackend() == uih::Backend::None && !ImGui::GetCurrentContext(); })) {
            result = Fail("the unload key did not remove the overlay");
            break;
        }
        run(30);
    }
    uih::Stop();
    if (result == 0)
        printf("PASS: removal and return\n");
    return result;
}

#ifdef _MSC_VER
#define UIH_NOINLINE __declspec(noinline)
#else
#define UIH_NOINLINE __attribute__((noinline))
#endif

UIH_NOINLINE int OwnTarget(int value) {
    volatile int doubled = value * 2;
    return doubled + 1;
}

int OwnDetour(int) { return -1; }

int (*volatile g_ownTarget)(int) = OwnTarget;

// The host hooks OwnTarget() with the MinHook the library uses, before
// uih::Start() or once the overlay runs: its hook must stay.
int RunOwnHooksMode(HWND window, Host& host, const Options& options) {
    auto run = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) {
            PumpMessages();
            host.Frame();
        }
    };
    auto waitFor = [&](auto condition) {
        for (ULONGLONG start = GetTickCount64(); !condition() && GetTickCount64() - start < kDetectionTimeoutMs;)
            run(1);
        return condition();
    };
    auto tap = [&](int key) {
        if (!PressKey(window, key))
            return false;
        run(5);
        HoldKey(key, false);
        return true;
    };
    auto hook = [] {
        void* target = reinterpret_cast<void*>(&OwnTarget);
        return MH_CreateHook(target, reinterpret_cast<void*>(&OwnDetour), nullptr) == MH_OK && MH_EnableHook(target) == MH_OK;
    };
    auto hooked = [] { return g_ownTarget(1) == -1; };
    auto active = [] { return uih::ActiveBackend() != uih::Backend::None; };

    if (options.ownHooks == "before") {
        if (MH_Initialize() != MH_OK || !hook() || !hooked())
            return Fail("the host could not place its hook");
        for (int cycle = 0; cycle < 2; ++cycle) {
            StartHook(options);
            bool started = waitFor(active);
            run(30);
            uih::Stop();
            if (!started)
                return Fail("the overlay did not start with MinHook already initialized");
            if (!hooked())
                return Fail("uih::Stop() removed the hook of the host");
        }
        if (MH_Uninitialize() != MH_OK)
            return Fail("uih::Stop() uninitialized the MinHook of the host");
        printf("PASS: hook of the host placed before the overlay\n");
        return 0;
    }

    StartHook(options);
    int result = 0;
    if (!waitFor(active))
        result = Fail("backend was not detected");
    BringToFront(window);
    run(30);
    if (result == 0 && (!hook() || !hooked()))
        result = Fail("the host could not place its hook");
    if (result == 0 && !tap(VK_INSERT))
        result = Skip("the host window does not have the focus");
    if (result == 0 && !waitFor([] { return uih::IsMenuOpen(); }))
        result = Fail("the menu did not open");
    if (result == 0 && !tap(VK_F11))
        result = Skip("the host window lost the focus");
    if (result == 0 && !waitFor([] { return uih::ActiveBackend() == uih::Backend::None && !ImGui::GetCurrentContext(); }))
        result = Fail("the unload key did not remove the overlay");
    if (result == 0) {
        run(60);
        if (!hooked())
            result = Fail("removing the overlay removed the hook of the host");
    }
    if (result == 0 && !tap(VK_INSERT))
        result = Skip("the host window lost the focus");
    if (result == 0 && !waitFor([&] { return uih::IsMenuOpen() && active(); }))
        result = Fail("the menu key did not bring the overlay back");
    if (result == 0 && !hooked())
        result = Fail("the return of the overlay removed the hook of the host");
    uih::Stop();
    if (result == 0)
        printf("PASS: hook of the host placed after the overlay\n");
    return result;
}

// A second window, with its own device and swap chain, presents after the
// first one every frame. The overlay stays on one window instead of moving at
// every present, follows the focus, and goes back to the first window when
// the second one stops presenting.
int RunSecondWindowMode(HWND window, Host& host, const Options& options) {
    constexpr int kSecondSize[2] = {400, 300};
    RECT rect{0, 0, kSecondSize[0], kSecondSize[1]};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    HWND second = CreateWindowExW(WS_EX_TOPMOST, L"uih_host", L"uih host 2", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, rect.right - rect.left,
                                  rect.bottom - rect.top, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    std::unique_ptr<Host> secondHost = options.sharedDevice ? host.ShareDevice(second, options) : CreateHost(options.api);
    if (!second || !secondHost || (!options.sharedDevice && !secondHost->Init(second, options))) {
        DestroyWindow(second);
        return Fail("the second window could not render");
    }
    bool presentSecond = true;
    auto run = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) {
            PumpMessages();
            host.Frame();
            if (presentSecond)
                secondHost->Frame();
        }
    };
    auto waitFor = [&](auto condition) {
        for (ULONGLONG start = GetTickCount64(); !condition() && GetTickCount64() - start < kDetectionTimeoutMs;)
            run(1);
        return condition();
    };
    // The size of the overlay is the client area of the window it is on.
    auto onWindow = [](HWND target) {
        RECT client{};
        GetClientRect(target, &client);
        if (!ImGui::GetCurrentContext())
            return false;
        ImVec2 display = ImGui::GetIO().DisplaySize;
        return display.x == client.right && display.y == client.bottom;
    };
    auto stays = [&](HWND target) {
        int frameCount = ImGui::GetFrameCount();
        run(60);
        int frames = ImGui::GetFrameCount() - frameCount;
        printf("%d overlay frames for 60 frames of each window\n", frames);
        return onWindow(target) && frames >= 55 && frames <= 61;
    };

    int result = 0;
    StartHook(options);
    if (!waitFor([] { return uih::ActiveBackend() != uih::Backend::None; }))
        result = Fail("backend was not detected");
    uih::SetMenuOpen(true);
    if (result == 0) {
        BringToFront(window);
        if (GetForegroundWindow() != window)
            result = Skip("the host window does not have the focus");
    }
    if (result == 0 && !waitFor([&] { return onWindow(window); }))
        result = Fail("the overlay is not on the focused window");
    if (result == 0 && !stays(window))
        result = Fail("the overlay does not stay on the focused window");
    if (result == 0) {
        BringToFront(second);
        if (GetForegroundWindow() != second)
            result = Skip("the second window does not get the focus");
    }
    if (result == 0 && !waitFor([&] { return onWindow(second); }))
        result = Fail("the overlay did not follow the focus to the second window");
    if (result == 0 && !stays(second))
        result = Fail("the overlay does not stay on the second window");
    if (result == 0) {
        presentSecond = false;
        if (!waitFor([&] { return onWindow(window); }))
            result = Fail("the overlay did not go back when the second window stopped presenting");
    }
    uih::Stop();
    secondHost.reset();
    DestroyWindow(second);
    if (result == 0)
        printf("PASS: %s with a second window\n", options.api.c_str());
    return result;
}

// The render callback faults with the menu open: the overlay is removed, the
// host keeps rendering, and the overlay comes back when the hook starts again.
int RunFaultMode(HWND window, Host& host, const Options& options) {
    const int visible = kWidth * kHeight / 100;
    auto run = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) {
            PumpMessages();
            host.Frame();
        }
    };
    auto waitFor = [&](auto condition) {
        for (ULONGLONG start = GetTickCount64(); !condition() && GetTickCount64() - start < kDetectionTimeoutMs;)
            run(1);
        return condition();
    };

    int result = 0;
    for (int cycle = 0; cycle < 2 && result == 0; ++cycle) {
        StartHook(options);
        if (!waitFor([] { return uih::ActiveBackend() != uih::Backend::None; })) {
            result = Fail(cycle ? "the hook did not start again after the fault" : "backend was not detected");
            break;
        }
        uih::SetMenuOpen(true);
        run(30);
        int pixels = CaptureWindow(window).overlayPixels;
        printf("cycle %d: %d overlay pixels with the menu open\n", cycle + 1, pixels);
        if (pixels < visible) {
            result = Fail("overlay is not visible on screen");
            break;
        }
        if (cycle == 1)
            break;
        g_fault = options.fault.c_str();
        bool removed = waitFor([] { return uih::ActiveBackend() == uih::Backend::None && !ImGui::GetCurrentContext(); });
        g_fault = nullptr;
        if (!removed) {
            result = Fail("the fault did not remove the overlay");
            break;
        }
        run(30);
        pixels = CaptureWindow(window).overlayPixels;
        printf("after the fault: %d overlay pixels, the host still renders\n", pixels);
        if (pixels >= visible)
            result = Fail("overlay is still visible after the fault");
        // A reference to a back buffer, or render state, left behind by the overlay makes it fail.
        RECT client{};
        GetClientRect(window, &client);
        if (result == 0 && !host.Resize(client.right, client.bottom))
            result = Fail("the host cannot resize its back buffers after the fault");
        run(5);
    }
    uih::Stop();
    if (result == 0)
        printf("PASS: %s fault\n", options.fault.c_str());
    return result;
}

int RunSwitchApiMode(std::unique_ptr<Host>& host, const Options& options) {
    auto run = [](Host& target, int frames) {
        for (int frame = 0; frame < frames; ++frame) {
            PumpMessages();
            target.Frame();
        }
    };
    StartHook(options);
    for (ULONGLONG start = GetTickCount64(); WaitingForBackend(start);)
        run(*host, 1);
    if (uih::ActiveBackend() != ExpectedBackend(options.api)) {
        uih::Stop();
        return Fail("backend was not detected");
    }
    uih::SetMenuOpen(true);
    run(*host, 30);

    RECT rect{0, 0, kWidth, kHeight};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    HWND focused = GetForegroundWindow();
    HWND window = CreateWindowExW(0, L"uih_host", L"uih host 2", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, rect.right - rect.left,
                                  rect.bottom - rect.top, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    // The new window does not get the focus, which the overlay would follow at once.
    if (focused)
        SetForegroundWindow(focused);
    std::unique_ptr<Host> next = CreateHost(options.switchApi);
    int result = 0;
    uih::Backend expected = ExpectedBackend(options.switchApi);
    bool ready = window && next->Init(window, options);
    // The first API presents until the second one is ready, so the overlay
    // cannot take its swap chain for a stalled one.
    run(*host, 5);
    host.reset();
    if (!ready) {
        result = Fail("the second API could not render");
    } else {
        for (ULONGLONG start = GetTickCount64(); uih::ActiveBackend() != expected && GetTickCount64() - start < kDetectionTimeoutMs;)
            run(*next, 1);
        run(*next, 15);
        int vertices = ImGui::GetCurrentContext() ? ImGui::GetIO().MetricsRenderVertices : 0;
        printf("%s backend active, %d vertices\n", uih::BackendName(uih::ActiveBackend()), vertices);
        if (uih::ActiveBackend() != expected || vertices == 0)
            result = Fail("the overlay did not follow the application to its second API");
    }
    uih::Stop();
    next.reset();
    DestroyWindow(window);
    if (result == 0)
        printf("PASS: %s, then %s\n", options.api.c_str(), options.switchApi.c_str());
    return result;
}

// Gives every allocation of Dear ImGui pages of its own, made inaccessible
// when it is freed: a thread that uses memory another thread released, as
// when both grow the same vector, crashes at once. 64-bit only: the address
// space is never reused.
void UseGuardedAllocator() {
#ifdef _WIN64
    static constexpr size_t kHeader = 16;
    ImGui::SetAllocatorFunctions(
        [](size_t size, void*) -> void* {
            auto* block = static_cast<uint8_t*>(VirtualAlloc(nullptr, size + kHeader, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
            if (!block)
                return nullptr;
            *reinterpret_cast<size_t*>(block) = size + kHeader;
            return block + kHeader;
        },
        [](void* pointer, void*) {
            if (!pointer)
                return;
            uint8_t* block = static_cast<uint8_t*>(pointer) - kHeader;
            VirtualFree(block, *reinterpret_cast<size_t*>(block), MEM_DECOMMIT);
        });
#endif
}

// Access violations raised in the process, even those the overlay recovers from.
std::atomic<int> g_accessViolations{0};

LONG CALLBACK CountAccessViolations(EXCEPTION_POINTERS* exception) {
    if (exception->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)
        ++g_accessViolations;
    return EXCEPTION_CONTINUE_SEARCH;
}

// uih::Stop() is called while a frame of the overlay outlasts its wait for
// the thread that presents: it must not release what that frame still uses.
int RunSlowFrameMode(HWND window, Host& host, const Options& options) {
    auto run = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) {
            PumpMessages();
            host.Frame();
        }
    };
    StartHook(options);
    for (ULONGLONG start = GetTickCount64(); WaitingForBackend(start);)
        run(1);
    if (uih::ActiveBackend() == uih::Backend::None) {
        uih::Stop();
        return Fail("backend was not detected");
    }
    uih::SetMenuOpen(true);
    run(30);

    PVOID handler = AddVectoredExceptionHandler(1, CountAccessViolations);
    g_slowFrameMs = static_cast<DWORD>(options.slowFrameMs);
    std::thread stop([] {
        // Once the slow frame started.
        Sleep(200);
        uih::Stop();
    });
    run(1);
    stop.join();
    run(30);
    RemoveVectoredExceptionHandler(handler);

    int result = 0;
    if (g_accessViolations > 0)
        result = Fail("the overlay raised an access violation");
    else if (ImGui::GetCurrentContext() || uih::ActiveBackend() != uih::Backend::None)
        result = Fail("hook did not release its resources");
    if (result != 0)
        return result;

    StartHook(options);
    for (ULONGLONG start = GetTickCount64(); WaitingForBackend(start);)
        run(1);
    uih::SetMenuOpen(true);
    run(30);
    bool back = ImGui::GetCurrentContext() && ImGui::GetIO().MetricsRenderVertices > 0;
    uih::Stop();
    if (!back)
        return Fail("the overlay did not come back after the slow frame");
    printf("PASS: %s, stopped during a frame of %d ms\n", options.api.c_str(), options.slowFrameMs);
    return result;
}

// The host renders on a thread of its own while the thread of the window
// dispatches a flood of input messages, and the hook starts and stops in the
// middle of it: the window procedure must not meet the overlay in Dear ImGui.
int RunRenderThreadMode(HWND window, const Options& options) {
    std::atomic<int> started{0};
    std::atomic<bool> done{false};
    std::thread render([&] {
        std::unique_ptr<Host> host = CreateHost(options.api);
        if (!host->Init(window, options)) {
            started = -1;
            return;
        }
        started = 1;
        while (!done)
            host->Frame();
    });
    auto pumpUntil = [](auto condition) {
        for (ULONGLONG start = GetTickCount64(); !condition() && GetTickCount64() - start < kDetectionTimeoutMs;)
            PumpMessages();
        return condition();
    };
    // Mouse moves, characters and keys, which Dear ImGui queues as events.
    auto flood = [&](auto until) {
        for (int i = 0; !until(); ++i) {
            PostMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(100 + i % 200, 100 + i % 50));
            PostMessageW(window, WM_CHAR, 'a' + i % 26, 0);
            PostMessageW(window, i % 2 ? WM_KEYUP : WM_KEYDOWN, VK_F13, 0);
            if (i % 200 != 199)
                continue;
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
    };

    PVOID handler = AddVectoredExceptionHandler(1, CountAccessViolations);
    int result = 0;
    pumpUntil([&] { return started != 0; });
    if (started != 1)
        result = Skip("the host could not render on its thread");
    for (int cycle = 0; cycle < 20 && result == 0; ++cycle) {
        // The input keeps coming while the overlay creates its context.
        StartHook(options);
        ULONGLONG start = GetTickCount64();
        auto active = [] { return uih::ActiveBackend() != uih::Backend::None && ImGui::GetCurrentContext(); };
        flood([&] { return active() || GetTickCount64() - start > kDetectionTimeoutMs; });
        if (!active()) {
            result = Fail("backend was not detected");
            break;
        }
        uih::SetMenuOpen(true);
        start = GetTickCount64();
        flood([&] { return GetTickCount64() - start > 250; });
        // Stopped from another thread, as the unload key does, while the input keeps coming.
        std::atomic<bool> stopped{false};
        std::thread stop([&] {
            uih::Stop();
            stopped = true;
        });
        flood([&] { return stopped.load(); });
        stop.join();
        if (g_accessViolations > 0)
            result = Fail("the overlay raised an access violation");
        else if (ImGui::GetCurrentContext())
            result = Fail("hook did not release its resources");
    }
    uih::Stop();
    done = true;
    render.join();
    RemoveVectoredExceptionHandler(handler);
    if (result == 0)
        printf("PASS: %s with a render thread\n", options.api.c_str());
    return result;
}

// Two threads present at once, each on a window of its own with its own
// API, and the focus goes from one window to the other. Each time the
// overlay moves, the thread of one API releases the backend of the other
// while the other thread still presents: what the hooks read of the overlay
// must not change under them. No access violation may occur, in the overlay
// or out of it, where it would crash the game, and the overlay must still
// run at the end.
int RunPresentRaceMode(HWND window, const Options& options) {
    RECT rect{0, 0, kWidth, kHeight};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    HWND second = CreateWindowExW(0, L"uih_host", L"uih host 2", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 150, 150, rect.right - rect.left,
                                  rect.bottom - rect.top, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    std::atomic<int> ready{0};
    std::atomic<bool> done{false};
    auto render = [&](HWND target, std::string api) {
        std::unique_ptr<Host> host = CreateHost(api);
        if (!target || !host->Init(target, options)) {
            ready = -2;
            return;
        }
        ++ready;
        while (!done)
            host->Frame();
    };
    std::thread first(render, window, options.api);
    std::thread other(render, second, options.presentRace);
    auto pumpUntil = [](auto condition) {
        for (ULONGLONG start = GetTickCount64(); !condition() && GetTickCount64() - start < kDetectionTimeoutMs;)
            PumpMessages();
        return condition();
    };

    PVOID handler = AddVectoredExceptionHandler(1, CountAccessViolations);
    int result = 0;
    if (!pumpUntil([&] { return ready != 1 && ready != 0; }) || ready != 2)
        result = Skip("the host could not render with both APIs");
    if (result == 0) {
        StartHook(options);
        if (!pumpUntil([] { return uih::ActiveBackend() != uih::Backend::None; }))
            result = Fail("backend was not detected");
        uih::SetMenuOpen(true);
    }
    // The focus changes 20 times, 300 ms apart: the backends taken over are counted.
    int changes = 0;
    uih::Backend seen = uih::ActiveBackend();
    for (int move = 0; move < 20 && result == 0; ++move) {
        HWND target = move % 2 ? window : second;
        BringToFront(target);
        if (GetForegroundWindow() != target) {
            result = Skip("the windows of the host do not get the focus");
            break;
        }
        for (ULONGLONG start = GetTickCount64(); GetTickCount64() - start < 300;) {
            PumpMessages();
            uih::Backend active = uih::ActiveBackend();
            if (active != uih::Backend::None && active != seen) {
                seen = active;
                ++changes;
            }
        }
    }
    if (result == 0) {
        printf("the overlay went from one API to the other %d times, %d access violations\n", changes, g_accessViolations.load());
        if (changes == 0)
            result = Fail("the overlay never moved to the other API");
        else if (!pumpUntil([] { return uih::ActiveBackend() != uih::Backend::None && ImGui::GetCurrentContext(); }))
            result = Fail("the overlay no longer runs");
    }
    uih::Stop();
    done = true;
    first.join();
    other.join();
    RemoveVectoredExceptionHandler(handler);
    DestroyWindow(second);
    if (result == 0 && g_accessViolations > 0)
        result = Fail("an access violation was raised while both APIs presented");
    if (result == 0)
        printf("PASS: %s and %s presenting on two threads\n", options.api.c_str(), options.presentRace.c_str());
    return result;
}

// Input the application reads while the menu is open ----------------------

struct RawInputSeen {
    bool keyPressed = false;
    long mouseMotion = 0;
};

RawInputSeen g_rawInput;

// Reads WM_INPUT before dispatching it, like engines that poll their message queue.
void PumpRawInput() {
    Pace();
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_INPUT) {
            RAWINPUT input{};
            UINT size = sizeof(input);
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(msg.lParam), RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER)) != static_cast<UINT>(-1)) {
                if (input.header.dwType == RIM_TYPEKEYBOARD && input.data.keyboard.VKey == VK_F13 && !(input.data.keyboard.Flags & RI_KEY_BREAK))
                    g_rawInput.keyPressed = true;
                if (input.header.dwType == RIM_TYPEMOUSE)
                    g_rawInput.mouseMotion += labs(input.data.mouse.lLastX) + labs(input.data.mouse.lLastY);
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

// What the window procedure of the host saw, like games that read their
// input there rather than in their message loop.
struct ProcedureInput {
    bool keyDown = false;
    bool rawKeyDown = false;
    bool closeRequested = false;
};

ProcedureInput g_procedureInput;

LRESULT CALLBACK HostInputProc(HWND window, UINT msg, WPARAM wParam, LPARAM lParam) {
    if ((msg == WM_KEYDOWN || msg == WM_KEYUP) && wParam == VK_F13)
        g_procedureInput.keyDown = msg == WM_KEYDOWN;
    if (msg == WM_INPUT) {
        RAWINPUT input{};
        UINT size = sizeof(input);
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER)) != static_cast<UINT>(-1) &&
            input.header.dwType == RIM_TYPEKEYBOARD) {
            if (input.data.keyboard.Flags & RI_KEY_BREAK) {
                if (input.data.keyboard.VKey == VK_F13)
                    g_procedureInput.rawKeyDown = false;
            } else if (input.data.keyboard.VKey == VK_F13) {
                g_procedureInput.rawKeyDown = true;
            }
        }
    }
    if (msg == WM_SYSCOMMAND && (wParam & 0xFFF0) == SC_CLOSE) {
        g_procedureInput.closeRequested = true;
        return 0;
    }
    return DefWindowProcW(window, msg, wParam, lParam);
}

struct InputState {
    bool asyncKey = false;
    bool keyState = false;
    bool keyboardState = false;
    bool directInputKey = false;
    RawInputSeen raw;
    POINT cursor{};
};

// Presses F13, which no application uses, and moves the mouse, then reports what the host reads.
InputState PressAndRead(Host& host, IDirectInputDevice8W* keyboard) {
    g_rawInput = {};
    keybd_event(VK_F13, static_cast<BYTE>(MapVirtualKeyW(VK_F13, MAPVK_VK_TO_VSC)), 0, 0);
    INPUT motion{};
    motion.type = INPUT_MOUSE;
    motion.mi.dx = 40;
    motion.mi.dy = 40;
    motion.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &motion, sizeof(motion));
    for (int frame = 0; frame < 10; ++frame) {
        PumpRawInput();
        host.Frame();
    }

    InputState state;
    state.asyncKey = (GetAsyncKeyState(VK_F13) & 0x8000) != 0;
    state.keyState = (GetKeyState(VK_F13) & 0x8000) != 0;
    BYTE keys[256] = {};
    GetKeyboardState(keys);
    state.keyboardState = (keys[VK_F13] & 0x80) != 0;
    BYTE directInputKeys[256] = {};
    if (keyboard && SUCCEEDED(keyboard->GetDeviceState(sizeof(directInputKeys), directInputKeys)))
        state.directInputKey = (directInputKeys[DIK_F13] & 0x80) != 0;
    state.raw = g_rawInput;
    GetCursorPos(&state.cursor);

    keybd_event(VK_F13, static_cast<BYTE>(MapVirtualKeyW(VK_F13, MAPVK_VK_TO_VSC)), KEYEVENTF_KEYUP, 0);
    for (int frame = 0; frame < 5; ++frame) {
        PumpRawInput();
        host.Frame();
    }
    return state;
}

void PrintInput(const char* label, const InputState& state) {
    printf("%s: GetAsyncKeyState %d, GetKeyState %d, GetKeyboardState %d, DirectInput %d, raw key %d, raw motion %ld, cursor %ld,%ld\n", label,
           state.asyncKey, state.keyState, state.keyboardState, state.directInputKey, state.raw.keyPressed, state.raw.mouseMotion, state.cursor.x,
           state.cursor.y);
}

// A key held when the menu opens and released while it is open must not
// stay down in the application, and Alt+F4 still closes its window.
int CheckReleaseWithMenuOpen(HWND window, Host& host, bool useDirectInput) {
    auto run = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) {
            PumpRawInput();
            host.Frame();
        }
    };
    BYTE scanCode = static_cast<BYTE>(MapVirtualKeyW(VK_F13, MAPVK_VK_TO_VSC));
    g_procedureInput = {};
    keybd_event(VK_F13, scanCode, 0, 0);
    run(10);
    bool rawSeen = useDirectInput || g_procedureInput.rawKeyDown;
    if (!g_procedureInput.keyDown || !rawSeen) {
        keybd_event(VK_F13, scanCode, KEYEVENTF_KEYUP, 0);
        run(5);
        return Skip("the key press did not reach the window procedure of the host");
    }
    uih::SetMenuOpen(true);
    run(5);
    keybd_event(VK_F13, scanCode, KEYEVENTF_KEYUP, 0);
    run(10);
    // Alt+F4, as the system reports it to the window with the focus.
    PostMessageW(window, WM_SYSKEYDOWN, VK_F4, 1 | (1 << 29));
    run(5);
    uih::SetMenuOpen(false);
    run(5);
    printf("procedure: key down %d, raw key down %d, close requested %d\n", g_procedureInput.keyDown, g_procedureInput.rawKeyDown,
           g_procedureInput.closeRequested);
    if (g_procedureInput.keyDown)
        return Fail("a key released while the menu was open stays down in the application");
    if (g_procedureInput.rawKeyDown)
        return Fail("a key released while the menu was open stays down in the raw input of the application");
    if (!g_procedureInput.closeRequested)
        return Fail("Alt+F4 does not close the window while the menu is open");
    return 0;
}

// The menu frees the cursor of a game that confines it to its window, and
// confines it again when it closes, to the rectangle the game asked for last.
int CheckCursorClip(HWND window, Host& host) {
    auto run = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) {
            PumpRawInput();
            host.Frame();
        }
    };
    RECT client{};
    GetClientRect(window, &client);
    MapWindowPoints(window, nullptr, reinterpret_cast<POINT*>(&client), 2);
    RECT clip{};
    ClipCursor(&client);
    GetClipCursor(&clip);
    if (!EqualRect(&clip, &client)) {
        ClipCursor(nullptr);
        return Skip("the host cannot confine the cursor");
    }
    uih::SetMenuOpen(true);
    run(5);
    RECT open{};
    GetClipCursor(&open);
    RECT inner = client;
    InflateRect(&inner, -10, -10);
    ClipCursor(&inner);
    run(5);
    uih::SetMenuOpen(false);
    run(5);
    GetClipCursor(&clip);
    ClipCursor(nullptr);
    printf("cursor clip: %ld,%ld %ld,%ld with the menu open, %ld,%ld %ld,%ld after it closed\n", open.left, open.top, open.right, open.bottom, clip.left,
           clip.top, clip.right, clip.bottom);
    if (EqualRect(&open, &client))
        return Fail("the cursor stays confined while the menu is open");
    if (!EqualRect(&clip, &inner))
        return Fail("the cursor is not confined again when the menu closes");

    // Stopping the hook closes the menu.
    ClipCursor(&client);
    uih::SetMenuOpen(true);
    run(5);
    uih::Stop();
    GetClipCursor(&clip);
    ClipCursor(nullptr);
    if (uih::IsMenuOpen())
        return Fail("the menu stays open after uih::Stop()");
    if (!EqualRect(&clip, &client))
        return Fail("the cursor is not confined again when uih::Stop() closes the menu");
    return 0;
}

// Checks that the keyboard and the mouse reach the host while the menu is
// closed, and that the host reads nothing while it is open. DirectInput
// registers the keyboard for raw input itself, and a process has one raw
// input target per device class, so raw input and DirectInput are checked
// in separate runs.
int RunInputMode(HWND window, Host& host, bool useDirectInput) {
    SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(HostInputProc));
    RAWINPUTDEVICE devices[] = {{0x01, 0x06, 0, window}, {0x01, 0x02, 0, window}};
    if (!useDirectInput)
        RegisterRawInputDevices(devices, 2, sizeof(RAWINPUTDEVICE));
    IDirectInput8W* directInput = nullptr;
    IDirectInputDevice8W* keyboard = nullptr;
    if (useDirectInput && SUCCEEDED(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W, reinterpret_cast<void**>(&directInput), nullptr)) &&
        SUCCEEDED(directInput->CreateDevice(GUID_SysKeyboard, &keyboard, nullptr))) {
        keyboard->SetDataFormat(&c_dfDIKeyboard);
        keyboard->SetCooperativeLevel(window, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);
        keyboard->Acquire();
    }

    StartHook(Options{});
    int result = 0;
    for (ULONGLONG start = GetTickCount64(); WaitingForBackend(start);) {
        PumpRawInput();
        host.Frame();
    }
    BringToFront(window);
    for (int frame = 0; frame < 30; ++frame) {
        PumpRawInput();
        host.Frame();
    }

    if (uih::ActiveBackend() == uih::Backend::None) {
        result = Fail("backend was not detected");
    } else if (GetForegroundWindow() != window) {
        result = Skip("the host window does not have the focus");
    } else {
        InputState closed = PressAndRead(host, keyboard);
        PrintInput("menu closed", closed);
        bool reached = useDirectInput ? closed.directInputKey : closed.raw.keyPressed && closed.raw.mouseMotion != 0;
        if (!closed.asyncKey || !closed.keyState || !closed.keyboardState || !reached) {
            result = Skip("the key press or the mouse motion did not reach the host");
        } else {
            uih::SetMenuOpen(true);
            POINT before{};
            GetCursorPos(&before);
            InputState open = PressAndRead(host, keyboard);
            PrintInput("menu open", open);
            uih::SetMenuOpen(false);
            if (open.asyncKey || open.keyState || open.keyboardState)
                result = Fail("the application reads the keyboard state while the menu is open");
            else if (open.directInputKey)
                result = Fail("DirectInput reports the key while the menu is open");
            else if (open.raw.keyPressed || open.raw.mouseMotion != 0)
                result = Fail("raw input reaches the application while the menu is open");
            else if (open.cursor.x != before.x || open.cursor.y != before.y)
                result = Fail("the cursor moves for the application while the menu is open");
        }
    }
    if (result == 0)
        result = CheckReleaseWithMenuOpen(window, host, useDirectInput);
    if (result == 0)
        result = CheckCursorClip(window, host);

    uih::Stop();
    if (keyboard) {
        keyboard->Unacquire();
        keyboard->Release();
    }
    if (directInput)
        directInput->Release();
    if (result == 0)
        printf("PASS: input via %s\n", useDirectInput ? "DirectInput" : "raw input");
    return result;
}

// Controller ---------------------------------------------------------------

using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
using FakeXInputSetButtonsFn = void(WINAPI*)(WORD);

// Drives a fake xinput1_4.dll, loaded before the hook so the game and the
// Win32 backend both use it: the menu buttons toggle the menu, and the game
// reads an idle controller while the menu is open.
int RunGamepadMode(HWND window, Host& host, const std::string& fake) {
    std::wstring path(fake.begin(), fake.end());
    HMODULE xinput = LoadLibraryW(path.c_str());
    auto setButtons = reinterpret_cast<FakeXInputSetButtonsFn>(reinterpret_cast<void*>(GetProcAddress(xinput, "FakeXInputSetButtons")));
    auto getState = reinterpret_cast<XInputGetStateFn>(reinterpret_cast<void*>(GetProcAddress(xinput, "XInputGetState")));
    if (!xinput || !setButtons || !getState)
        return Fail("the fake XInput library did not load");

    auto run = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) {
            PumpMessages();
            host.Frame();
        }
    };
    auto gameButtons = [&] {
        XINPUT_STATE state{};
        getState(0, &state);
        return state.Gamepad.wButtons;
    };
    auto press = [&](WORD buttons) {
        setButtons(buttons);
        run(5);
        setButtons(0);
        run(5);
    };

    StartHook(Options{});
    for (ULONGLONG start = GetTickCount64(); WaitingForBackend(start);)
        run(1);
    // XInput is hooked after the graphics API, by MinHook, which writes a jump at the start of the function.
    auto hooked = [&] {
        uint8_t first = *reinterpret_cast<const volatile uint8_t*>(reinterpret_cast<void*>(getState));
        return first == 0xE9 || first == 0xEB;
    };
    for (ULONGLONG start = GetTickCount64(); !hooked() && GetTickCount64() - start < kDetectionTimeoutMs;)
        run(1);
    BringToFront(window);
    run(30);

    int result = 0;
    const WORD menuButtons = XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB;
    if (uih::ActiveBackend() == uih::Backend::None) {
        result = Fail("backend was not detected");
    } else if (!hooked()) {
        result = Fail("XInput was not hooked");
    } else if (GetForegroundWindow() != window) {
        result = Skip("the host window does not have the focus");
    } else {
        setButtons(XINPUT_GAMEPAD_A);
        run(5);
        bool readClosed = gameButtons() == XINPUT_GAMEPAD_A;
        setButtons(0);
        run(5);
        press(menuButtons);
        bool opened = uih::IsMenuOpen();
        setButtons(XINPUT_GAMEPAD_A);
        run(5);
        bool readOpen = gameButtons() != 0;
        bool navigated = ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown);
        setButtons(0);
        run(5);
        press(menuButtons);
        printf("game reads A with the menu closed: %d, menu opened: %d, game reads A with the menu open: %d, menu reads A: %d, menu closed: %d\n",
               readClosed, opened, readOpen, navigated, !uih::IsMenuOpen());
        if (!readClosed)
            result = Fail("the game does not read the controller while the menu is closed");
        else if (!opened)
            result = Fail("the menu buttons did not open the menu");
        else if (readOpen)
            result = Fail("the game reads the controller while the menu is open");
        else if (!navigated)
            result = Fail("the menu does not read the controller");
        else if (uih::IsMenuOpen())
            result = Fail("the menu buttons did not close the menu");
    }

    uih::Stop();
    FreeLibrary(xinput);
    if (result == 0)
        printf("PASS: gamepad\n");
    return result;
}

// Streamline ---------------------------------------------------------------

// The game renders while a fake sl.interposer.dll loads its plugins: the hook
// must not touch Direct3D before the game asks for frame tokens, and must then
// hook dxgi.dll rather than the swap chains the fake one wraps. The host
// presents the swap chain of Windows, as Streamline does in the end.
int RunStreamlineMode(HWND window, Host& host, const Options& options) {
    std::wstring path(options.streamline.begin(), options.streamline.end());
    HMODULE module = LoadLibraryW(path.c_str());
    auto proc = [&](const char* name) { return reinterpret_cast<void*>(module ? GetProcAddress(module, name) : nullptr); };
    auto start = reinterpret_cast<bool (*)()>(proc("FakeStreamlineStart"));
    auto loaded = reinterpret_cast<void (*)()>(proc("FakeStreamlineLoaded"));
    auto earlyCalls = reinterpret_cast<int (*)()>(proc("FakeStreamlineEarlyCalls"));
    auto newFrameToken = reinterpret_cast<int (*)(void**, const uint32_t*)>(proc("slGetNewFrameToken"));
    if (!start || !loaded || !earlyCalls || !newFrameToken || !start())
        return Fail("the fake Streamline did not load");

    StartHook(options);
    for (int frame = 0; frame < 120; ++frame) {
        PumpMessages();
        host.Frame();
    }
    int early = earlyCalls();
    bool tooSoon = uih::ActiveBackend() != uih::Backend::None;
    printf("%d calls while the plugins were loading\n", early);

    loaded();
    auto run = [&](int frames) {
        for (int frame = 0; frame < frames; ++frame) {
            void* token = nullptr;
            newFrameToken(&token, nullptr);
            PumpMessages();
            host.Frame();
        }
    };
    for (ULONGLONG begin = GetTickCount64(); WaitingForBackend(begin);)
        run(1);
    uih::SetMenuOpen(true);
    BringToFront(window);
    run(60);
    int pixels = CaptureWindow(window).overlayPixels;
    printf("backend: %s, %d overlay pixels\n", uih::BackendName(uih::ActiveBackend()), pixels);

    int result = 0;
    if (early > 0 || tooSoon)
        result = Fail("the hook used Direct3D while Streamline loaded its plugins");
    else if (uih::ActiveBackend() == uih::Backend::None)
        result = Fail("backend was not detected");
    else if (pixels < kWidth * kHeight / 100)
        result = Fail("overlay is not visible on screen");
    uih::Stop();
    // The fake library stays loaded: the factories of dxgi.dll lead into it.
    if (result == 0)
        printf("PASS: streamline\n");
    return result;
}

// Calls the export a target imports when the DLL is renamed to dinput8.dll.
int RunProxyMode(const Options& options) {
    using DirectInput8CreateFn = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, void**, void*);
    constexpr GUID kDirectInput8W = {0xBF798031, 0x483A, 0x4DA2, {0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00}};
    constexpr DWORD kDirectInputVersion = 0x0800;

    std::wstring path(options.proxy.begin(), options.proxy.end());
    HMODULE module = LoadLibraryW(path.c_str());
    if (!module)
        return Fail("LoadLibrary failed");
    auto create = reinterpret_cast<DirectInput8CreateFn>(reinterpret_cast<void*>(GetProcAddress(module, "DirectInput8Create")));
    if (!create)
        return Fail("DirectInput8Create is not exported");
    IUnknown* directInput = nullptr;
    HRESULT result = create(GetModuleHandleW(nullptr), kDirectInputVersion, kDirectInput8W, reinterpret_cast<void**>(&directInput), nullptr);
    if (FAILED(result) || !directInput)
        return Fail("DirectInput8Create was not forwarded to the system library");
    directInput->Release();
    FreeLibrary(module);
    if (!GetModuleHandleW(path.c_str()))
        return Fail("DLL unloaded while used as a proxy");
    printf("PASS: proxy via %s\n", options.proxy.c_str());
    return 0;
}

// A crash of the host prints where it happened and, when UIH_TEST_DUMPS
// names a directory, writes uih_host-<pid>.dmp there, as the CI keeps it.
using MiniDumpWriteDumpFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                          PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
MiniDumpWriteDumpFn g_writeDump = nullptr;
char g_dumpPath[MAX_PATH] = {};

LONG WINAPI ReportCrash(EXCEPTION_POINTERS* exception) {
    void* address = exception->ExceptionRecord->ExceptionAddress;
    HMODULE module = nullptr;
    char name[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCSTR>(address), &module))
        GetModuleFileNameA(module, name, sizeof(name));
    printf("CRASH: exception 0x%08lX at %s+0x%llx, thread %lu\n", exception->ExceptionRecord->ExceptionCode, name,
           static_cast<unsigned long long>(static_cast<char*>(address) - reinterpret_cast<char*>(module)), GetCurrentThreadId());
    if (g_writeDump && g_dumpPath[0]) {
        HANDLE file = CreateFileA(g_dumpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            MINIDUMP_EXCEPTION_INFORMATION info{GetCurrentThreadId(), exception, FALSE};
            auto type = static_cast<MINIDUMP_TYPE>(MiniDumpWithDataSegs | MiniDumpWithHandleData | MiniDumpWithIndirectlyReferencedMemory |
                                                   MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules);
            if (g_writeDump(GetCurrentProcess(), GetCurrentProcessId(), file, type, &info, nullptr, nullptr))
                printf("CRASH: dump written to %s\n", g_dumpPath);
            CloseHandle(file);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void InstallCrashReport() {
    char directory[MAX_PATH] = {};
    DWORD length = GetEnvironmentVariableA("UIH_TEST_DUMPS", directory, sizeof(directory));
    if (length > 0 && length < sizeof(directory)) {
        CreateDirectoryA(directory, nullptr);
        snprintf(g_dumpPath, sizeof(g_dumpPath), "%s\\uih_host-%lu.dmp", directory, GetCurrentProcessId());
        // Loaded now: the crash may come from the loader lock or the heap.
        g_writeDump = reinterpret_cast<MiniDumpWriteDumpFn>(reinterpret_cast<void*>(GetProcAddress(LoadLibraryW(L"dbghelp.dll"), "MiniDumpWriteDump")));
    }
    SetUnhandledExceptionFilter(ReportCrash);
}

} // namespace

int main(int argc, char** argv) {
    // Keeps the output of a test that crashes.
    setvbuf(stdout, nullptr, _IONBF, 0);
    InstallCrashReport();
    Options options;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--api" && i + 1 < argc) options.api = argv[++i];
        else if (arg == "--inject-at" && i + 1 < argc) options.injectAt = atoi(argv[++i]);
        else if (arg == "--dll" && i + 1 < argc) options.dll = argv[++i];
        else if (arg == "--preview" && i + 1 < argc) options.preview = argv[++i];
        else if (arg == "--proxy" && i + 1 < argc) options.proxy = argv[++i];
        else if (arg == "--scale" && i + 1 < argc) options.scale = static_cast<float>(atof(argv[++i]));
        else if (arg == "--menu-key" && i + 1 < argc) options.menuKey = static_cast<int>(strtol(argv[++i], nullptr, 0));
        else if (arg == "--unload-key" && i + 1 < argc) options.unloadKey = static_cast<int>(strtol(argv[++i], nullptr, 0));
        else if (arg == "--resize") options.resize = true;
        else if (arg == "--reload") options.reload = true;
        else if (arg == "--fullscreen") options.fullscreen = true;
        else if (arg == "--remove") options.remove = true;
        else if (arg == "--own-hooks" && i + 1 < argc) options.ownHooks = argv[++i];
        else if (arg == "--fault" && i + 1 < argc) options.fault = argv[++i];
        else if (arg == "--second-window") options.secondWindow = true;
        else if (arg == "--shared-device") options.sharedDevice = true;
        else if (arg == "--composition") options.composition = true;
        else if (arg == "--capture-frame") options.captureFrame = true;
        else if (arg == "--remote") options.remote = true;
        else if (arg == "--remote-memory") options.remote = options.remoteMemory = true;
        else if (arg == "--remote-advanced") options.remote = options.remoteMemory = options.remoteAdvanced = true;
        else if (arg == "--textures" && i + 1 < argc) options.textures = atoi(argv[++i]);
        else if (arg == "--remove-device") options.removeDevice = true;
        else if (arg == "--transfer-only") options.transferOnly = true;
        else if (arg == "--ignore-suboptimal") options.ignoreSuboptimal = true;
        else if (arg == "--render-thread") options.renderThread = true;
        else if (arg == "--resubclass") options.resubclass = true;
        else if (arg == "--c-api") options.cApi = true;
        else if (arg == "--bench" && i + 1 < argc) options.benchFrames = atoi(argv[++i]);
        else if (arg == "--recreate-context") options.recreateContext = true;
        else if (arg == "--switch-api" && i + 1 < argc) options.switchApi = argv[++i];
        else if (arg == "--present-race" && i + 1 < argc) options.presentRace = argv[++i];
        else if (arg == "--slow-frame" && i + 1 < argc) options.slowFrameMs = atoi(argv[++i]);
        else if (arg == "--gpu-latency" && i + 1 < argc) options.gpuLatencyMs = atoi(argv[++i]);
        else if (arg == "--bound-framebuffer") options.boundFramebuffer = true;
        else if (arg == "--warp") options.warp = true;
        else if (arg == "--capture") options.capture = true;
        else if (arg == "--device-proc-addr") options.deviceProcAddr = true;
        else if (arg == "--decoy-queue") options.decoyQueue = true;
        else if (arg == "--format" && i + 1 < argc) options.format = argv[++i];
        else if (arg == "--hdr-off") options.hdrOff = true;
        else if (arg == "--settle" && i + 1 < argc) options.settleMs = atoi(argv[++i]);
        else if (arg == "--input" && i + 1 < argc) options.input = argv[++i];
        else if (arg == "--gamepad" && i + 1 < argc) options.gamepad = argv[++i];
        else if (arg == "--streamline" && i + 1 < argc) options.streamline = argv[++i];
        else if (arg == "--engine" && i + 1 < argc) options.engine = argv[++i];
        else if (arg == "--mono" && i + 2 < argc) options.mono = argv[++i], options.monoAssembly = argv[++i];
        else if (arg == "--mono-root" && i + 1 < argc) options.monoRoot = argv[++i];
        else if (arg == "--unreal" && i + 1 < argc) options.unreal = atoi(argv[++i]);
        else if (arg == "--dump-sdk" && i + 1 < argc) options.dumpSdk = argv[++i];
        else if (arg == "--sdk-test" && i + 1 < argc) options.sdkTest = argv[++i];
    }
    if (!options.proxy.empty())
        return RunProxyMode(options);
    uih::Backend expected = ExpectedBackend(options.api);
    if (expected == uih::Backend::None) {
        printf("usage: uih_host --api d3d9|d3d9ex|d3d10|d3d11|d3d12|vulkan|opengl [--inject-at N] [--scale S] [--resize] [--reload] [--remove] [--own-hooks before|after] [--fault access|exception|draw] [--second-window [--shared-device]] [--composition] [--capture-frame] [--remote [--remote-memory] [--remote-advanced] [--engine fake-runtime] [--mono runtime Game.dll [--mono-root dir]] [--unreal 4|5 [--dump-sdk path]]] [--unreal 4|5 --sdk-test library] [--textures N] [--remove-device] [--transfer-only] [--ignore-suboptimal] [--render-thread] [--resubclass] [--c-api] [--bench frames] [--recreate-context] [--switch-api api] [--present-race api] [--slow-frame ms] [--gpu-latency ms] [--bound-framebuffer] [--warp] [--capture] [--device-proc-addr] [--decoy-queue] [--format srgb|float|hdr10] [--settle ms] [--input raw|directinput] [--gamepad fake-xinput.dll] [--dll path [--menu-key vk] [--unload-key vk]] [--preview path]\n       uih_host --proxy path\n");
        return 2;
    }

    WNDCLASSEXW windowClass{sizeof(WNDCLASSEXW), CS_OWNDC, DefWindowProcW, 0, 0, GetModuleHandleW(nullptr), nullptr, nullptr, nullptr, nullptr, L"uih_host", nullptr};
    RegisterClassExW(&windowClass);
    // Before the first allocation of Dear ImGui.
    if (options.renderThread)
        UseGuardedAllocator();
    RECT rect{0, 0, kWidth, kHeight};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    // Screen captures need the window above everything else.
    DWORD exStyle = options.capture || !options.streamline.empty() || !options.dll.empty() || !options.fault.empty() ? WS_EX_TOPMOST : 0;
    HWND window = CreateWindowExW(exStyle, L"uih_host", L"uih host", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100,
                                  rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, windowClass.hInstance, nullptr);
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
    if (options.remote)
        g_remoteHostProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(CountRemoteKeys)));
    PumpMessages();

    // Created before the hook starts, registered with its context on the first frame.
    std::vector<uint32_t> pixels(32 * 32, IM_COL32(200, 100, 50, 255));
    g_texture = uih::CreateTexture(pixels.data(), 32, 32);
    if (options.textures > 0) {
        std::vector<uint32_t> probe(4 * 4, IM_COL32(kProbe[0], kProbe[1], kProbe[2], 255));
        for (int i = 0; i < options.textures; ++i)
            if (ImTextureData* texture = uih::CreateTexture(probe.data(), 4, 4))
                g_textures.push_back(texture);
        size_t expected = std::min<size_t>(options.textures, uih::kMaxTextures - 1);
        printf("%zu textures created, %zu expected\n", g_textures.size(), expected);
        if (g_textures.size() != expected)
            return Fail("the texture limit was not applied");
    }

    if (options.cApi) {
        if (const char* failure = uih_test_check_c_api())
            return Fail(failure);
        printf("C interface: defaults and names checked\n");
    }
    if (options.benchFrames > 0) {
        g_syncInterval = 0;
        g_pace = false;
    }
    // A library loaded by the host is the one copy of the hook in the process.
    if (options.injectAt == 0 && options.dll.empty() && options.preview.empty() && options.benchFrames <= 0)
        StartHook(options);

    if (options.fullscreen && !getenv("UIH_TEST_FULLSCREEN"))
        return Skip("changes the display mode: set UIH_TEST_FULLSCREEN=1 to run it");

    if (!options.presentRace.empty()) {
        int result = RunPresentRaceMode(window, options);
        DestroyWindow(window);
        return result;
    }
    if (options.renderThread) {
        int result = RunRenderThreadMode(window, options);
        DestroyWindow(window);
        return result;
    }

    std::unique_ptr<Host> host = CreateHost(options.api);
    if (!host->Init(window, options)) {
        printf("SKIP: %s is not available on this machine\n", options.api.c_str());
        uih::Stop();
        return kSkip;
    }
    if (!options.switchApi.empty()) {
        int result = RunSwitchApiMode(host, options);
        DestroyWindow(window);
        return result;
    }
    if (options.secondWindow) {
        int result = RunSecondWindowMode(window, *host, options);
        host.reset();
        DestroyWindow(window);
        return result;
    }
    if (!options.fault.empty()) {
        int result = RunFaultMode(window, *host, options);
        host.reset();
        DestroyWindow(window);
        return result;
    }
    if (options.remove) {
        int result = RunRemoveMode(window, *host);
        host.reset();
        DestroyWindow(window);
        return result;
    }
    if (!options.ownHooks.empty()) {
        int result = RunOwnHooksMode(window, *host, options);
        host.reset();
        DestroyWindow(window);
        return result;
    }
    if (!options.gamepad.empty()) {
        int result = RunGamepadMode(window, *host, options.gamepad);
        host.reset();
        DestroyWindow(window);
        return result;
    }
    if (!options.streamline.empty()) {
        int result = RunStreamlineMode(window, *host, options);
        host.reset();
        DestroyWindow(window);
        return result;
    }
    if (options.slowFrameMs > 0) {
        int result = RunSlowFrameMode(window, *host, options);
        host.reset();
        DestroyWindow(window);
        return result;
    }
    if (!options.input.empty()) {
        int result = RunInputMode(window, *host, options.input == "directinput");
        host.reset();
        DestroyWindow(window);
        return result;
    }
    if (!options.preview.empty()) {
        int result = RunPreviewMode(window, *host, options);
        host.reset();
        return result;
    }
    if (options.benchFrames > 0) {
        int result = RunBenchMode(window, *host, options);
        host.reset();
        DestroyWindow(window);
        return result;
    }
    if (!options.dll.empty()) {
        int result = RunDllMode(window, *host, options);
        host.reset();
        DestroyWindow(window);
        return result;
    }

    int frame = 0;
    ULONGLONG injectTime = GetTickCount64();
    int activeFrame = -1;
    int activeImGuiFrame = 0;
    int stopFrame = -1;
    int cycle = 1;
    int result = 0;
    while (result == 0) {
        PumpMessages();
        if (frame == options.injectAt && frame > 0) {
            StartHook(options);
            injectTime = GetTickCount64();
        }
        host->Frame();
        ++frame;

        if (activeFrame < 0) {
            if (uih::ActiveBackend() == expected) {
                activeFrame = frame;
                activeImGuiFrame = ImGui::GetCurrentContext() ? ImGui::GetFrameCount() : 0;
                printf("%s backend active after %d frames\n", options.api.c_str(), frame - options.injectAt);
                uih::SetMenuOpen(true);
                if (options.resubclass && cycle == 1)
                    SubclassWindow(window);
            } else if (frame > options.injectAt && GetTickCount64() - injectTime > kDetectionTimeoutMs) {
                result = Fail("backend was not detected");
            }
        } else if (stopFrame < 0 && frame == activeFrame + 60) {
            if (!ImGui::GetCurrentContext() || ImGui::GetIO().MetricsRenderVertices == 0) {
                result = Fail("ImGui did not render any geometry");
                break;
            }
            printf("ImGui rendered %d vertices\n", ImGui::GetIO().MetricsRenderVertices);
            if (options.resubclass && !ProcedureChainWorks(window)) {
                result = Fail("the procedures of the window no longer chain");
                break;
            }
            int imguiFrames = ImGui::GetFrameCount() - activeImGuiFrame;
            if (imguiFrames > frame - activeFrame + 1) {
                printf("ImGui ran %d frames for %d presents\n", imguiFrames, frame - activeFrame);
                result = Fail("the overlay is drawn more than once per frame");
                break;
            }
            if (!(ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NavEnableGamepad)) {
                result = Fail("gamepad navigation is off while the menu is open");
                break;
            }
            if (options.scale > 0.0f && ImGui::GetStyle().FontScaleDpi != options.scale) {
                result = Fail("the interface scale was not applied");
                break;
            }
            if (!g_setupCalled) {
                result = Fail("the setup callback was not called");
                break;
            }
            if (g_texture->Status != ImTextureStatus_OK || g_texture->GetTexID() == ImTextureID_Invalid) {
                result = Fail("the texture was not uploaded");
                break;
            }
            for (ImTextureData* texture : g_textures)
                if (result == 0 && (texture->Status != ImTextureStatus_OK || texture->GetTexID() == ImTextureID_Invalid))
                    result = Fail("a texture was not uploaded");
            if (result)
                break;
            if (options.captureFrame) {
                std::vector<uint8_t> pixels;
                uint32_t width = 0;
                uint32_t height = 0;
                bool captured = false;
                std::atomic<bool> finished{false};
                std::thread capture([&] {
                    captured = uih::CaptureFrame(pixels, width, height, 5000);
                    finished = true;
                });
                while (!finished) {
                    PumpMessages();
                    host->Frame();
                }
                capture.join();
                if (!captured) {
                    result = Fail("the frame could not be captured");
                    break;
                }
                // The menu covers the probe, and the capture is taken before the overlay.
                const uint8_t* probe = pixels.data() + (static_cast<size_t>(kProbeY) * width + kProbeX) * 4;
                printf("captured %ux%u, probe color %d %d %d\n", width, height, probe[0], probe[1], probe[2]);
                if (width != static_cast<uint32_t>(kWidth) || height != static_cast<uint32_t>(kHeight)) {
                    result = Fail("the capture does not have the size of the back buffer");
                    break;
                }
                const float* clear = kClear;
                for (int i = 0; i < 3; ++i) {
                    if (abs(probe[i] - static_cast<int>(clear[i] * 255.0f + 0.5f)) > 3) {
                        result = Fail("the capture does not show the frame of the game alone");
                        break;
                    }
                }
                if (result)
                    break;
            }
            if (options.remote) {
                result = RemoteScenario(window, options.remoteMemory, options.remoteAdvanced, [&] {
                    PumpMessages();
                    host->Frame();
                });
                if (result)
                    break;
            }
            if (!options.sdkTest.empty()) {
                result = SdkScenario(options.sdkTest, [&] {
                    PumpMessages();
                    host->Frame();
                });
                if (result)
                    break;
            }
            if (options.removeDevice) {
                if (!host->RemoveDevice()) {
                    result = Skip("the host cannot remove its device");
                    break;
                }
                ULONGLONG start = GetTickCount64();
                for (int i = 0; i < 30; ++i) {
                    PumpMessages();
                    host->Frame();
                }
                ULONGLONG elapsed = GetTickCount64() - start;
                printf("30 frames on the removed device in %llu ms\n", elapsed);
                if (elapsed > 3000) {
                    result = Fail("the overlay holds up the frames of the removed device");
                    break;
                }
                host.reset();
                host = CreateHost(options.api);
                if (!host->Init(window, options)) {
                    result = Fail("the host could not create a new device");
                    break;
                }
                for (int i = 0; i < 60; ++i) {
                    PumpMessages();
                    host->Frame();
                }
                int vertices = ImGui::GetCurrentContext() ? ImGui::GetIO().MetricsRenderVertices : 0;
                printf("new device: %d vertices\n", vertices);
                if (vertices == 0 || g_texture->Status != ImTextureStatus_OK) {
                    result = Fail("the overlay did not come back on the new device");
                    break;
                }
            }
            if (options.hdrOff) {
                // The overlay draws with the PQ curve on the HDR10 swap chain.
                if (options.capture && !ProbeMatches(CaptureWindow(window))) {
                    result = Fail("overlay colors are altered on the HDR10 swap chain");
                    break;
                }
                // The player turns HDR off while the hook is stopped, as
                // between the unload key and the menu key of a DLL that stays
                // loaded: the hook does not see the new color space, and must
                // not keep the one it saw before.
                uih::Stop();
                if (!host->TurnHdrOff()) {
                    result = Fail("the host could not set its swap chain to the SDR color space");
                    break;
                }
                StartHook(options);
                for (ULONGLONG start = GetTickCount64(); WaitingForBackend(start);) {
                    PumpMessages();
                    host->Frame();
                }
                uih::SetMenuOpen(true);
                for (int i = 0; i < 60; ++i) {
                    PumpMessages();
                    host->Frame();
                }
                printf("HDR turned off while the hook was stopped: %s backend active again\n", uih::BackendName(uih::ActiveBackend()));
                if (uih::ActiveBackend() != expected) {
                    result = Fail("backend was not detected after the restart");
                    break;
                }
            }
            if (options.recreateContext) {
                if (!host->RecreateContext()) {
                    result = Fail("the host could not create a new context");
                    break;
                }
                // Beyond the frames the overlay waits before it follows another context.
                for (int i = 0; i < 120; ++i) {
                    PumpMessages();
                    host->Frame();
                }
                int vertices = ImGui::GetCurrentContext() ? ImGui::GetIO().MetricsRenderVertices : 0;
                printf("new context: %d vertices\n", vertices);
                if (vertices == 0) {
                    result = Fail("the overlay did not come back in the new context");
                    break;
                }
                if (!host->TexturesIntact()) {
                    result = Fail("the overlay deleted or changed textures of the new context");
                    break;
                }
            }
            if (options.resize) {
                for (const auto& size : kResizes) {
                    ResizeWindow(window, size[0], size[1]);
                    if (!host->Resize(size[0], size[1])) {
                        result = Fail("the host could not resize its back buffers");
                        break;
                    }
                    for (int i = 0; i < 30; ++i) {
                        PumpMessages();
                        host->Frame();
                    }
                    // A screen too small for the window makes the system shrink it.
                    RECT client{};
                    GetClientRect(window, &client);
                    ImVec2 display = ImGui::GetIO().DisplaySize;
                    printf("resized to %ldx%ld: overlay %.0fx%.0f, %d vertices\n", client.right, client.bottom, display.x, display.y,
                           ImGui::GetIO().MetricsRenderVertices);
                    if (display.x != client.right || display.y != client.bottom || ImGui::GetIO().MetricsRenderVertices == 0) {
                        result = Fail("the overlay did not follow the new size");
                        break;
                    }
                }
                if (result)
                    break;
            }
            if (options.fullscreen) {
                const bool exclusive = options.api != "vulkan" && options.api != "opengl";
                for (bool on : {true, false}) {
                    bool switched = exclusive ? host->Fullscreen(on) : CoverDisplay(window, on) && host->Resize(kFullscreen[0], kFullscreen[1]);
                    if (!on) {
                        ResizeWindow(window, kWidth, kHeight);
                        switched = host->Resize(kWidth, kHeight) && switched;
                    }
                    if (!switched) {
                        result = Fail(on ? "the host could not switch to fullscreen" : "the host could not leave fullscreen");
                        break;
                    }
                    for (int i = 0; i < 60; ++i) {
                        PumpMessages();
                        host->Frame();
                    }
                    RECT client{};
                    GetClientRect(window, &client);
                    MONITORINFO monitor{sizeof(monitor)};
                    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY), &monitor);
                    long monitorWidth = monitor.rcMonitor.right - monitor.rcMonitor.left;
                    long monitorHeight = monitor.rcMonitor.bottom - monitor.rcMonitor.top;
                    ImVec2 display = ImGui::GetIO().DisplaySize;
                    printf("%s: monitor %ldx%ld, window %ldx%ld, overlay %.0fx%.0f, %d vertices\n", on ? "fullscreen" : "windowed", monitorWidth,
                           monitorHeight, client.right, client.bottom, display.x, display.y, ImGui::GetIO().MetricsRenderVertices);
                    // Virtual machines may emulate DXGI's exclusive mode without a mode change: the window covers the monitor either way.
                    if (on && (client.right != monitorWidth || client.bottom != monitorHeight)) {
                        result = Fail("the window does not cover the display in fullscreen");
                        break;
                    }
                    if (display.x != client.right || display.y != client.bottom || ImGui::GetIO().MetricsRenderVertices == 0) {
                        result = Fail("the overlay did not follow the display mode");
                        break;
                    }
                }
                if (result)
                    break;
            }
            if (options.capture) {
                Capture capture = CaptureWindow(window);
                printf("%d overlay pixels captured\n", capture.overlayPixels);
                // The clear color of a linear back buffer is not the reference one.
                if (options.format.empty() && capture.overlayPixels < kWidth * kHeight / 100) {
                    result = Fail("overlay is not visible on screen");
                    break;
                }
                if (!ProbeMatches(capture)) {
                    SaveCapture(capture, options.api + (options.format.empty() ? "" : "-" + options.format));
                    result = Fail("overlay colors are altered");
                    break;
                }
            }
            // A client stays connected and silent: Stop() must not wait for it.
            RemoteClient idle;
            if (options.remote && !idle.Open()) {
                result = Fail("the remote control does not accept a second client");
                break;
            }
            ULONGLONG stopStart = GetTickCount64();
            uih::Stop();
            stopFrame = frame;
            if (options.remote) {
                ULONGLONG stopMs = GetTickCount64() - stopStart;
                bool served = WaitNamedPipeW(RemotePipePath().c_str(), 0) || GetLastError() != ERROR_FILE_NOT_FOUND;
                printf("Stop() took %llu ms with a remote client connected\n", stopMs);
                if (stopMs > 3000 || served)
                    result = Fail("uih::Stop() did not end the remote control");
                if (!PatchRestoredAtStop())
                    result = Fail("uih::Stop() did not restore the code the assistant patched");
            }
            if (ImGui::GetCurrentContext() || uih::ActiveBackend() != uih::Backend::None)
                result = Fail("hook did not release its resources");
            else if (g_texture->GetTexID() != ImTextureID_Invalid)
                result = Fail("the texture was not released");
            for (ImTextureData* texture : g_textures)
                if (result == 0 && texture->GetTexID() != ImTextureID_Invalid)
                    result = Fail("a texture was not released");
        } else if (stopFrame >= 0 && frame == stopFrame + 60) {
            if (!options.reload || cycle == 2)
                break;
            printf("starting the hook again\n");
            ++cycle;
            StartHook(options);
            injectTime = GetTickCount64();
            activeFrame = -1;
            stopFrame = -1;
        }
    }

    uih::Stop();
    uih::DestroyTexture(g_texture);
    for (ImTextureData* texture : g_textures)
        uih::DestroyTexture(texture);
    int validationErrors = host->ValidationErrors();
    if (result == 0 && validationErrors > 0)
        result = Fail("the validation layer reported errors");
    host.reset();
    DestroyWindow(window);
    if (result == 0)
        printf("PASS: %s\n", options.api.c_str());
    return result;
}
