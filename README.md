<div align="center">

# Universal-Dear-ImGui-Hook

**One drop-in [Dear ImGui](https://github.com/ocornut/imgui) overlay compatible with all DirectX (9, 10, 11, 12), Vulkan, and OpenGL games — plus built-in AI remote control (MCP), memory tools, and a Unity/Unreal explorer.**

[![build](https://github.com/Sh0ckFR/Universal-Dear-ImGui-Hook/actions/workflows/build.yml/badge.svg?branch=master)](https://github.com/Sh0ckFR/Universal-Dear-ImGui-Hook/actions/workflows/build.yml)
[![release](https://img.shields.io/github/v/release/Sh0ckFR/Universal-Dear-ImGui-Hook)](https://github.com/Sh0ckFR/Universal-Dear-ImGui-Hook/releases/latest)
[![license](https://img.shields.io/github/license/Sh0ckFR/Universal-Dear-ImGui-Hook)](LICENSE)
![platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux%20%7C%20Steam%20Deck-blue)
![MCP](https://img.shields.io/badge/AI-MCP%20server-8A2BE2)

[Quick start](#quick-start) · [Features](#features) · [AI & MCP](#remote-control-by-an-ai-assistant) · [In-game AI chat](docs/AI_CHAT.md) · [API](#api) · [Building](#building) · [Compatibility](docs/COMPATIBILITY.md)

[![Live technical demo (click for 30 FPS MP4)](docs/demo.gif)](docs/demo.mp4?raw=1)

*Live 42 s technical demo ([download/play 720p 30 FPS MP4](docs/demo.mp4?raw=1)): runtime D3D11 injection, custom MCP tools, game clock pause/slow-mo, memory scan & freeze, DR3 hardware breakpoint + Zydis NOP patch, and live Unreal Engine 5.8 SDK dump.*

</div>

**Build once, inject anywhere.** Universal-Dear-ImGui-Hook works with **every DirectX (Direct3D 9, 9Ex, 10, 11, 12) and Vulkan game** — as well as OpenGL 3.0+ — across Windows, Linux (X11, XWayland, and native Wayland), and Steam Deck / Proton. It automatically detects the game's graphics API at runtime (whether injected before or after graphics initialization), ships as a **single zero-dependency file** (`.dll` or `.so`), and adds **≤ 0.07 ms/frame** of overhead.

| Graphics API | Windows (x86, x64) | Linux (x86-64, ARM64) |
| --- | :---: | :---: |
| **DirectX 9 / 9Ex** (Direct3D 9) | ✅ | ✅ Windows DLL under Wine / Proton |
| **DirectX 10 / 11 / 12** (Direct3D 10–12) | ✅ | ✅ Windows DLL under Wine / Proton |
| **Vulkan** | ✅ | ✅ |
| **OpenGL 3.0+** | ✅ WGL | ✅ GLX, EGL |

> [!IMPORTANT]
> **Use only on single-player games and your own software.** Anti-cheat systems detect injected DLLs and can ban your account. While AI remote control is enabled, any local program on your machine can control the game — and with `remoteMemory`, read and write its memory.

## Features

**Overlay & Reliability**

- ⌨️ **Clean input isolation.** Press `INSERT` (or `L3 + R3` on an XInput controller) to toggle the menu, and `F11` to remove the overlay and unload the DLL. While open, keyboard, mouse, and controller input stay inside the menu instead of leaking to the game.
- 🛡️ **Crash-safe by design** *(MSVC Windows & Linux)*. Access violations or C++ exceptions inside the overlay or your menu safely remove the overlay instead of crashing the game; press the menu key to restore it.
- 🖼️ **Textures, clean screenshots & HDR.** Upload RGBA images for `ImGui::Image()` with `uih::CreateTexture()`, grab clean frames without the overlay via `uih::CaptureFrame()`, and render sharp, color-accurate UI across multiple windows, high-DPI displays, sRGB, float, and HDR10 back buffers.
- 📦 **Zero-dependency drop-in & real-game CI.** Dear ImGui, MinHook, Zydis, and Vulkan headers are vendored with static runtimes; load via any injector, as a `dinput8.dll` proxy (Windows/Proton), or with `LD_PRELOAD` (Linux/Steam Deck). Every commit is tested in [DDNet](https://ddnet.org/) and [Godot](https://godotengine.org/) across DirectX, Vulkan, OpenGL, Linux, and Wine ([benchmarks & matrix](docs/COMPATIBILITY.md)).

**AI Control, Memory & Game Engines**

- 🤖 **MCP remote control & in-game AI chat.** Let any MCP assistant (Antigravity IDE, Gemini CLI, Claude Code, Cursor, …) see the game, press keys, click, pause or slow down game time, and call your own custom tools (`uih::RegisterTool()`), or chat directly inside the game overlay using Claude Code or Gemini CLI ([chat guide](docs/AI_CHAT.md), [MCP reference](docs/MCP.md)).
- 🔬 **Memory, breakpoints & live code patching.** Scan values and byte patterns, follow and discover static pointer chains, freeze values in a live watch list, catch writing instructions with hardware breakpoints (*What writes*), disassemble x86/x64 code with Zydis, generate update-proof signatures, and patch instructions safely (auto-restored on unload).
- 🧩 **Unity & Unreal Engine explorer + C++ SDK.** Browse live Mono/IL2CPP and Unreal Engine 4.22–5.x classes, objects, properties, and functions by name, invoke functions on the game thread, and export a standalone single-header [C++17 trainer SDK](docs/UNREAL_SDK.md) for Unreal games.

<details>
<summary><b>Screenshot: example menu & Dear ImGui demo in Direct3D 11</b></summary>

![The example menu next to the Dear ImGui demo window, drawn by the hook in a Direct3D 11 application](imgui.png)

</details>

## Quick start

### 1. Download a prebuilt library

Grab the binary matching the **game's** architecture from [Releases](https://github.com/Sh0ckFR/Universal-Dear-ImGui-Hook/releases) (or latest [CI artifacts](https://github.com/Sh0ckFR/Universal-Dear-ImGui-Hook/actions)):

| Target game | Release file |
| --- | --- |
| Windows, 64-bit | `Universal-ImGui-Hook-msvc-x64.dll` |
| Windows, 32-bit | `Universal-ImGui-Hook-msvc-Win32.dll` |
| Linux, x86-64 / ARM64 | `Universal-ImGui-Hook-linux-x86_64.so` / `-linux-aarch64.so` *(glibc 2.28+)* |

Each platform file ships in **five variants** (suffix before `.dll`/`.so`, e.g., `Universal-ImGui-Hook-msvc-x64-ai.dll`):

| Suffix | Enabled settings | Pick this variant when you want to |
| --- | --- | --- |
| *(none)* | Menu only | Add [your own ImGui menu](#writing-your-menu) with no AI remote control |
| `-remote` | `remoteControl` | Let an AI assistant see and play the game (screenshots, banners, input, [custom tools](docs/MCP.md#tools-of-your-own)) |
| `-memory` | `remoteControl`, `remoteMemory` | Also scan/edit memory, inspect [Unity & Unreal objects](docs/MCP.md#engine-tools), and dump the [C++ SDK](docs/UNREAL_SDK.md) |
| `-advanced` | `remoteControl`, `aiAdvancedFeatures` | Use the [in-game AI chat](docs/AI_CHAT.md) (Claude or Gemini), typing, mouse dragging, and game speed control without memory access |
| `-ai` | All three | Everything above, plus the in-game **Engine** tab, function calls, pointer chains, watch list/freeze, *What writes*, Zydis disassembly, patching, and signatures |

> [!WARNING]
> Use the suffixed variants (`-remote`, `-memory`, `-advanced`, `-ai`) on **single-player games only**: any local program can then control the game, and with `-memory` or `-ai`, read and write its memory. When in doubt on a single-player game, take `-ai`.

<details>
<summary>Verify downloaded binaries (SHA256 & GitHub attestation)</summary>

Each release includes `SHA256SUMS` and a GitHub build provenance attestation:

```sh
gh attestation verify Universal-ImGui-Hook-msvc-x64.dll --repo Sh0ckFR/Universal-Dear-ImGui-Hook
```

</details>

### 2. Or build from source

**Windows**: open `Universal-ImGui-Hook.sln` in Visual Studio 2022+ and build `Release|x64` (or `Release|Win32`). Output: `build/vs/x64/Release/Universal-ImGui-Hook.dll` (or `x86`).

**Linux**:

```sh
sudo apt install cmake ninja-build g++ pkg-config libxcb1-dev
cmake --preset linux && cmake --build --preset linux
LD_PRELOAD=$PWD/build/linux/Universal-ImGui-Hook.so ./game
```

See [Building](#building) for MinGW-w64, cross-compilation, and CMake options (including `-DUIH_EXAMPLE_VARIANT=remote|memory|advanced|ai`).

### 3. Make it yours

Only files in `example/` need editing; `src/` stays untouched:

| To customize | Edit |
| --- | --- |
| Overlay menu UI | `example/menu.cpp` (standard Dear ImGui code called every frame) |
| Hotkeys, controller combo, API, scale, AI flags | `example/config.cpp` |
| Custom AI tools | `RegisterExampleTools()` in `example/menu.cpp` ([docs](docs/MCP.md#tools-of-your-own)) |
| Fonts & ImGui style | `config.setup` callback in `example/dllmain.cpp` (Windows) or `example/preload.cpp` (Linux) |

## Usage

### Windows

| Method | How to load | `F11` behavior |
| --- | --- | --- |
| **Injector** | Use any DLL injector, `LoadLibrary`, or `python remote/uih_mcp.py inject game.exe path/to.dll` | Removes overlay and unloads the DLL |
| **Proxy `dinput8.dll`** *(no injector)* | Rename to `dinput8.dll` next to the game executable. On Wine/Proton, set Steam launch options to `WINEDLLOVERRIDES="dinput8=n,b" %command%` | Hides overlay (`INSERT` restores it; DLL remains loaded as `DirectInput8Create` proxy) |

> [!TIP]
> Set `UIH_DEBUG=1` in the game's environment (or `config.debugLog = true`) to emit logs to `OutputDebugString` (readable with [DebugView](https://learn.microsoft.com/sysinternals/downloads/debugview)).

### Linux & Steam Deck

```sh
LD_PRELOAD=/path/to/Universal-ImGui-Hook.so ./game
```

- **Steam (native Linux game)**: set launch options to `LD_PRELOAD=/path/to/Universal-ImGui-Hook.so %command%`.
- **Steam Deck / Proton (Windows game)**: drop the Windows DLL as `dinput8.dll` next to the game executable and set `WINEDLLOVERRIDES="dinput8=n,b" %command%`.
- **Logs**: run with `UIH_DEBUG=1` to print diagnostics to `stderr`.
- **`F11`**: removes the overlay and hooks; `INSERT` brings them back (preloaded libraries cannot unload).
- **Controller toggle on Steam Deck**: `menuButtons` uses XInput (Windows DLL / Proton). For native Linux games, bind `INSERT` to a Deck button via Steam Input.

### Settings

Settings are compiled into the example library via `example/config.cpp`:

```cpp
void ApplySettings(uih::Config& config) {
    config.menuKey = VK_INSERT;                              // opens and closes the menu
    config.unloadKey = VK_F11;                               // removes the overlay, unloads the DLL
    config.menuButtons = uih::GamepadL3 | uih::GamepadR3;    // controller combo, 0 to disable
    config.backend = uih::Backend::None;                     // graphics API, None auto-detects
    config.scale = 0.0f;                                     // UI scale, 0 follows window DPI
    config.remoteControl = false;                            // AI remote control (MCP)
    config.remotePipe = "universal-imgui-hook";              // pipe (Windows) or socket (Linux) name
    config.remoteMemory = false;                             // memory & Unity/Unreal engine tools
    config.aiAdvancedFeatures = false;                       // advanced tools & AI Advanced Features window
}
```

<details>
<summary><b>All setting values</b></summary>

| Setting | Values |
| --- | --- |
| `menuKey`, `unloadKey` | Windows: [virtual-key codes](https://learn.microsoft.com/windows/win32/inputdev/virtual-key-codes) (`VK_F1`, `'M'`). Linux: X11 keysyms (`0xffbe` for `XK_F1`) in the `#else` branch. `0` disables. |
| `menuButtons` | Bitwise OR of `uih::GamepadA`, `B`, `X`, `Y`, `L1`, `R1`, `L3`, `R3`, `Start`, `Back`, `DpadUp/Down/Left/Right` (first XInput controller, Windows only). |
| `backend` | `Backend::None` (auto-detect), or force `D3D9`, `D3D10`, `D3D11`, `D3D12`, `Vulkan`, `OpenGL`. |
| `scale` | `0` follows game window DPI; e.g., `1.5` renders at 150%. |
| `remoteControl`, `remotePipe` | Serves local pipe `\\.\pipe\<remotePipe>` (Windows) or Unix socket `$XDG_RUNTIME_DIR/<remotePipe>` (Linux). |
| `remoteMemory` | With `remoteControl`: enables [memory tools](docs/MCP.md#memory-tools) and [Unity/Unreal engine tools](docs/MCP.md#engine-tools). |
| `aiAdvancedFeatures` | With `remoteControl`: enables [advanced gameplay tools](docs/MCP.md#advanced-tools), the *AI Advanced Features* window, and the in-game chat (adds advanced memory/code tools when `remoteMemory` is also `true`). |

</details>

## Writing your menu

`DrawMenu()` in `example/menu.cpp` runs every frame between `ImGui::NewFrame()` and `ImGui::Render()`. The entry point (`example/dllmain.cpp` or `example/preload.cpp`) wires it up:

```cpp
uih::Config config;
ApplySettings(config);         // example/config.cpp
config.render = DrawMenu;      // every frame
config.setup = LoadFonts;      // on ImGui context creation (fonts, style)
config.module = module;        // Windows: module freed by unloadKey
uih::Start(config);
```

Upload RGBA images once and draw them with standard `ImGui::Image()`:

```cpp
static ImTextureData* logo = uih::CreateTexture(pixels, 64, 64);
ImGui::Image(logo->GetTexRef(), ImVec2(64, 64));
```

### Using the hook as a library

Link `uih::uih` via CMake `FetchContent` to pull in `include/uih.h` and Dear ImGui headers (`tests/consumer/` is a full CI-tested example):

```cmake
include(FetchContent)
FetchContent_Declare(uih
    GIT_REPOSITORY https://github.com/Sh0ckFR/Universal-Dear-ImGui-Hook.git
    GIT_TAG v2.1.2)
FetchContent_MakeAvailable(uih)
target_link_libraries(my_overlay PRIVATE uih::uih)
```

On Linux, linking `uih::uih` into a shared library automatically applies `src/linux/exports.map` so only hooked symbols are exported.

## Remote control by an AI assistant

Connect any [Model Context Protocol](https://modelcontextprotocol.io) (MCP) client to the hook through `remote/uih_mcp.py` (over a local named pipe on Windows or Unix socket on Linux), or use `remote/uih_chat.py` for the built-in in-game AI chat (Claude Code or Gemini CLI):

```mermaid
flowchart LR
    A["MCP Assistant<br/>(Antigravity, Gemini CLI, Claude Code, …)"] -- "MCP (stdio)" --> B["remote/uih_mcp.py"]
    B -- "Named pipe / Unix socket" --> C["Hook inside the game"]
```

### Quick setup

1. **Load a release variant** (`-remote`, `-memory`, `-advanced`, or `-ai` — or build with `-DUIH_EXAMPLE_VARIANT=ai`) into a single-player game and verify with `python remote/uih_mcp.py check`.
2. **Connect your assistant** — choose one:
   - **Antigravity IDE**: open this repository — the bundled workspace plugin (`.agents/plugins/universal-imgui-hook/`) registers the MCP server, rules, and skill automatically (or add it globally to `~/.gemini/config/mcp_config.json`; see [docs/MCP.md](docs/MCP.md#setup)).
   - **Gemini CLI**: run `gemini` in this repository (auto-configured via `.gemini/settings.json`), or install globally with:
     ```sh
     gemini extensions install https://github.com/Sh0ckFR/Universal-Dear-ImGui-Hook
     ```
   - **Claude Code**:
     ```sh
     claude mcp add game -- python C:/path/to/Universal-Dear-ImGui-Hook/remote/uih_mcp.py
     ```
   - **In-game chat overlay (Claude or Gemini)**: run `python remote/uih_chat.py` (or `--assistant gemini`), press `INSERT` in-game, and open **AI Advanced Features → Chat**.
   - **Claude Desktop / Cursor / other MCP clients**: point `mcpServers` to `python` + `remote/uih_mcp.py` (see [docs/MCP.md](docs/MCP.md#setup)).

### Full documentation

| Guide | What it covers |
| --- | --- |
| [**In-game AI chat (Claude & Gemini)**](docs/AI_CHAT.md) | Step-by-step setup, bridge options (`--assistant`, `--model`, `--pipe`), and troubleshooting |
| [**MCP tools & AI Advanced Features**](docs/MCP.md) | Complete reference for gameplay, memory, breakpoints, Zydis disassembler, patching, Unity/Unreal tools, custom `uih::RegisterTool()`, and security notes |
| [**Unreal Engine C++ SDK generator**](docs/UNREAL_SDK.md) | Exporting a standalone zero-dependency C++17 trainer header with `engine_dump` |
| [**Raw line protocol**](remote/PROTOCOL.md) | Writing your own custom client directly over the pipe or socket |

## API

All C++ declarations live in `include/uih.h` under the `uih` namespace:

| Function | Description |
| --- | --- |
| `Start(config)` | Installs hooks on a worker thread and returns immediately. Safe from `DllMain` or a library constructor. |
| `Stop()` | Tears down the overlay, GPU resources, and hooks synchronously. Do not call from `DllMain` or inside a hook. |
| `ActiveBackend()`, `BackendName(backend)` | Active graphics backend (`Backend::None` before the first frame). |
| `IsMenuOpen()`, `SetMenuOpen(open)` | Reads or toggles menu visibility (also toggled by `menuKey`). |
| `AIAdvancedFeaturesEnabled()`, `DrawAIAdvancedFeatures(open)` | Checks AI window availability and draws the *AI Advanced Features* window inside `render`. |
| `CreateTexture(rgba, w, h)`, `DestroyTexture(tex)` | Thread-safe RGBA texture upload/release (up to `kMaxTextures = 256`), preserved across backend switches. |
| `CaptureFrame(pixels, w, h, timeoutMs)` | Copies the next clean game frame as RGBA pixels (8/10-bit back buffers). Call from any thread except `render`. |
| `RegisterTool(...)`, `UnregisterTool(name)`, `ToolArgument(args, key)` | Exposes [custom game tools](docs/MCP.md#tools-of-your-own) to MCP assistants, executed on the render thread. |

<details>
<summary><b>All <code>uih::Config</code> fields</b></summary>

| Field | Default | Description |
| --- | --- | --- |
| `render` | `nullptr` | Called every frame between `ImGui::NewFrame()` and `ImGui::Render()` |
| `setup` | `nullptr` | Called when the ImGui context is created (and on device/window switches) |
| `backend` | `None` | Restricts hooking to one API; `None` selects the first that presents |
| `menuKey`, `unloadKey` | `INSERT`, `F11` | Virtual-key codes (Windows) or X11 keysyms (Linux) |
| `menuButtons` | `GamepadL3 \| GamepadR3` | XInput button combo to toggle menu (`0` to disable, Windows only) |
| `scale` | `0` | UI scale factor (`0` follows window DPI) |
| `module` | `nullptr` | Windows: `HMODULE` unloaded by `unloadKey` (`nullptr` hides overlay instead) |
| `debugLog` | `false` | Emits logs to `OutputDebugString` (Windows) or `stderr` (Linux) |
| `remoteControl` | `false` | Starts the local named-pipe / Unix-socket remote control server |
| `remotePipe` | `"universal-imgui-hook"` | Pipe (`\\.\pipe\<name>`) or socket (`$XDG_RUNTIME_DIR/<name>`) identifier |
| `remoteMemory` | `false` | Enables memory scanning/editing and Unity/Unreal engine tools |
| `aiAdvancedFeatures` | `false` | Enables advanced tools, in-game chat, and *AI Advanced Features* window |

</details>

### From C and other languages

`include/uih_c.h` exposes the entire API as an exception-free C ABI inside the same binary — ready for C, Rust, Zig, or Python `ctypes` alongside Dear ImGui C bindings such as [cimgui](https://github.com/cimgui/cimgui):

```c
#include "uih_c.h"

static void render(void) { /* your menu, with cimgui */ }

void start_overlay(void) {
    uih_config config;
    uih_config_init(&config);
    config.render = render;
    uih_start(&config);
}
```

`uih_capture_frame()` passes pixels to a callback, `uih_create_texture()` returns `void*`, and `uih_register_tool()` / `uih_tool_argument()` / `uih_tool_answer()` / `uih_tool_fail()` expose custom MCP tools with zero manual memory management.

## How it works

```mermaid
flowchart LR
    A["Game presents a frame"] --> B["Hooked present<br/>(Present, vkQueuePresentKHR, *SwapBuffers)"]
    B --> C["Your render callback<br/>builds ImGui draw data"]
    C --> D["Backend renders overlay<br/>onto the back buffer"]
    D --> E["Original present"]
```

`Start()` locates each graphics API's present function via dummy objects + MinHook on Windows, or symbol interposition on Linux. Each frame invokes your `render` callback and composites Dear ImGui onto the back buffer while preserving graphics state, isolating game input when the menu is open, and catching overlay faults safely.

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for full internals (hook points, HDR10/sRGB handling, teardown, input isolation, and the remote server).

## Building

| Target | Output | CMake presets |
| --- | --- | --- |
| Windows 64-bit | `Universal-ImGui-Hook.dll` | `msvc-x64`, `mingw-x64` |
| Windows 32-bit | `Universal-ImGui-Hook.dll` | `msvc-x86`, `mingw-x86` |
| Native Linux | `Universal-ImGui-Hook.so` | `linux` |

Each preset outputs to `build/<preset>`.

**Visual Studio 2022+** ("Desktop development with C++"):
- Open `Universal-ImGui-Hook.sln` (builds into `build/vs/<x64|x86>/<config>/`), or
- Open the folder directly (uses `CMakePresets.json`), or
- CLI: `cmake --preset msvc-x64 && cmake --build --preset msvc-x64`.

<details>
<summary><b>MinGW-w64 on Windows</b></summary>

From an [MSYS2](https://www.msys2.org/) UCRT64 shell (or with [winlibs](https://winlibs.com/) in `PATH`):

```sh
pacman -S mingw-w64-ucrt-x86_64-toolchain mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja
cmake --preset mingw-x64 && cmake --build --preset mingw-x64
```

</details>

<details>
<summary><b>Cross-compiling Windows DLL from Linux or macOS</b></summary>

Use the `mingw-x64` or `mingw-x86` presets with the toolchain files in `cmake/`:

| System | Packages |
| --- | --- |
| Debian / Ubuntu | `cmake ninja-build g++-mingw-w64-x86-64 g++-mingw-w64-i686` |
| Fedora | `cmake ninja-build mingw64-gcc-c++ mingw32-gcc-c++` |
| Arch | `cmake ninja mingw-w64-gcc` |
| macOS (Homebrew) | `cmake ninja mingw-w64` |

</details>

<details>
<summary><b>Native Linux build</b></summary>

Use the `linux` preset (`CC=clang CXX=clang++` for Clang):

| Distribution | Packages |
| --- | --- |
| Debian / Ubuntu | `cmake ninja-build g++ pkg-config libxcb1-dev` |
| Fedora | `cmake ninja-build gcc-c++ pkgconf-pkg-config libxcb-devel libstdc++-static` |
| Arch | `base-devel cmake ninja libxcb` |

At runtime, only `libxcb` and a glibc at least as recent as the build machine's are required. For portable builds or Steam Linux Runtime, build on an older distro or use the prebuilt release.

</details>

<details>
<summary><b>CMake options & minimum versions</b></summary>

Pass options at configure time (e.g., `-DUIH_BUILD_TESTS=ON`):

| Option | Default | Effect |
| --- | --- | --- |
| `UIH_BUILD_EXAMPLE` | `ON` *(top-level)* | Builds the example DLL or `.so` |
| `UIH_EXAMPLE_VARIANT` | `""` | Builds a release variant: empty (menu only), `remote`, `memory`, `advanced`, or `ai` |
| `UIH_EXAMPLE_AI` | `OFF` | Shorthand for `UIH_EXAMPLE_VARIANT=ai` |
| `UIH_BUILD_TESTS` | `OFF` | Builds `uih_host` and registers the CTest suite |
| `UIH_STATIC_RUNTIME` | `ON` *(top-level)* | Links the C and C++ runtimes statically |
| `UIH_SANITIZE` | `OFF` | Enables ASan + UBSan on Linux with GCC |

**Minimum versions**: CMake 3.21, Visual Studio 2022, MinGW-w64 11 + GCC 13, GCC 13 or Clang 18 on Linux; Windows 10+ at runtime (Ubuntu 22.04's MinGW-w64 headers are too old for D3D12).

</details>

## Tests

Enable `-DUIH_BUILD_TESTS=ON` to build `uih_host` and run the full CTest suite:

```sh
cmake --preset msvc-x64 -DUIH_BUILD_TESTS=ON && cmake --build --preset msvc-x64
ctest --test-dir build/msvc-x64 -C Release
```

> [!NOTE]
> Some tests inject real keyboard and mouse input and are skipped if the host window loses focus — leave input untouched while they run.

- [tests/README.md](tests/README.md) documents every test scenario, headless/software rendering, debug/validation layers, and CI jobs.
- [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md) lists all CI-verified games, APIs, toolchains, and frame-time benchmarks (**≤ 0.07 ms/frame** on an RTX 4070 SUPER across all APIs).

## Contributing

Bug reports, fixes, and feature PRs are welcome:
- [CONTRIBUTING.md](CONTRIBUTING.md) — project principles, coding rules, and release workflow.
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — codebase map and design details.
- [SECURITY.md](SECURITY.md) — private vulnerability reporting.

## Limitations

<details>
<summary><b>Windows</b></summary>

- `CaptureFrame()` supports 8-bit and 10-bit back buffers only (floating-point HDR buffers are not captured; HDR10 frames return raw PQ values).
- On HDR10 swap chains, PQ encoding is active when the color space is set after hooking or when the window is on an HDR display. Late injection on an SDR display may show shifted colors until HDR is toggled.
- Pre-existing Vulkan swap chains show the overlay once recreated (presents return `VK_SUBOPTIMAL_KHR` to prompt recreation).
- Native ARM64 Windows is unsupported (MinHook supports x86/x64 only).
- `game_speed` hooks Windows timing APIs; rare games timing exclusively via raw `rdtsc` remain real time.
- MinGW-w64 builds catch C++ exceptions but not access violations (no SEH); official releases use MSVC.

</details>

<details>
<summary><b>Linux</b></summary>

- Input is intercepted via X11 or native Wayland (`wl_pointer` / `wl_keyboard` listeners). IMEs are not handled, and game-grabbed pointers stay grabbed while the menu is open.
- On Wayland, `zwp_locked_pointer_v1` stays locked (relative motion drives the ImGui cursor); keys use `libxkbcommon` (falling back to US layout); `wl_proxy_add_dispatcher` listeners, newer protocol versions, and private event queues read inside present are not intercepted; Wayland UI scale is fixed at 1.
- 32-bit Linux games, OpenGL ES, and statically linked GL/Vulkan loaders are unsupported.
- `game_speed` requires `LD_PRELOAD` (interposes `clock_gettime()`); a paused game sleeping on its own clock may spin a core until resumed.

</details>

AI tool caveats are covered in [Good to know](docs/MCP.md#good-to-know).

## Credits

- **Core libraries**: [Dear ImGui](https://github.com/ocornut/imgui) (Omar Cornut & contributors), [MinHook](https://github.com/TsudaKageyu/minhook) (Tsuda Kageyu), [Zydis](https://github.com/zyantific/zydis) (zyantific), [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) (Khronos Group), [stb_image](https://github.com/nothings/stb) (Sean Barrett).
- **CI & testing**: [Mesa](https://www.mesa3d.org/) llvmpipe/lavapipe, [mesa-dist-win](https://github.com/pal1000/mesa-dist-win), [DDNet](https://ddnet.org/), [Godot](https://godotengine.org/), and [Wine](https://www.winehq.org/).
- **Related projects**: [kiero](https://github.com/Rebzzel/kiero) (where this project began), [UniversalHookX](https://github.com/bruhmoment21/UniversalHookX), [hudhook](https://github.com/veeenu/hudhook), and [HydraHook](https://github.com/nefarius/HydraHook).
- **Protocol**: [Model Context Protocol](https://modelcontextprotocol.io).

| Contributor | Role |
| --- | --- |
| [Sh0ckFR](https://github.com/Sh0ckFR) | Author and maintainer |
| [Revan600](https://github.com/Revan600) | ImGui and input hooks |
| [Rebzzel](https://github.com/Rebzzel) | Original kiero hook base |
| [primemb](https://github.com/primemb) | Dear ImGui & kiero updates, input hook improvements |
| [SirMestre](https://github.com/SirMestre) | Buffer count type fix |

Thanks to everyone who reported bugs, tested games, or starred the repository.

## Support

Universal-Dear-ImGui-Hook is free and MIT-licensed. If it saved you time or helped power your project, consider [sponsoring](https://github.com/sponsors/Sh0ckFR) or starring the repository. ⭐

## License

MIT License — see [LICENSE](LICENSE) for details.
