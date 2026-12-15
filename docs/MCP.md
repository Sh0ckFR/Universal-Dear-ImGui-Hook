# AI Remote Control & MCP Reference

Universal-Dear-ImGui-Hook lets any [Model Context Protocol](https://modelcontextprotocol.io) (MCP) assistant — Antigravity IDE, Gemini CLI, Claude Code, Claude Desktop, Cursor, or your own client — see the game, show messages to the player, send keyboard and mouse input, inspect memory and code, and browse live Unity and Unreal Engine objects. It works on every supported graphics API, including X11, XWayland, and native Wayland on Linux.

```mermaid
flowchart LR
    A["MCP assistant<br/>(Antigravity, Gemini CLI, Claude Code, …)"] -- "MCP on stdin/stdout" --> B["remote/uih_mcp.py"]
    B -- "named pipe / Unix socket" --> C["Library in the game"]
```

For the built-in in-game chat window (powered by Claude Code or Gemini CLI), see [In-game AI chat](AI_CHAT.md).

## Setup

### 1. Enable remote control and load the library

Download a release variant (`-remote`, `-memory`, `-advanced`, or `-ai` — see [Quick start](../README.md#quick-start)), or configure CMake with `-DUIH_EXAMPLE_VARIANT=remote|memory|advanced|ai` (or edit `example/config.cpp`), then load the library into the game as described in [step 1](AI_CHAT.md#step-1-get-the-library-with-the-chat-on) and [step 2](AI_CHAT.md#step-2-load-the-library-into-the-game) of the chat guide.

Only `config.remoteControl` is required; `remoteMemory` and `aiAdvancedFeatures` unlock additional tools. `config.remotePipe` names the local pipe (`\\.\pipe\universal-imgui-hook`) or Unix socket (`$XDG_RUNTIME_DIR/universal-imgui-hook`). Verify the connection at any time with:

```sh
python remote/uih_mcp.py check
```

### 2. Register the MCP server with your assistant

Register `remote/uih_mcp.py` once — your assistant starts it automatically when a session opens and communicates over stdin/stdout.

**Antigravity IDE:**

- **Automatic in this repository**: opening this repository in Antigravity IDE automatically discovers the bundled workspace plugin at `.agents/plugins/universal-imgui-hook/`, which registers the `universal-imgui-hook` MCP server, workflow rules, and `game-remote-control` skill.
- **Global (use from any workspace)**: add the server to `~/.gemini/config/mcp_config.json` (on Windows, `%USERPROFILE%\.gemini\config\mcp_config.json`):

```json
{
  "mcpServers": {
    "universal-imgui-hook": {
      "command": "python",
      "args": ["C:/path/to/Universal-Dear-ImGui-Hook/remote/uih_mcp.py"]
    }
  }
}
```

**Gemini CLI:**

- **Automatic in this repository**: `.gemini/settings.json` registers `universal-imgui-hook` automatically when you run `gemini` in the repository root.
- **Global install as a Gemini CLI extension** (bundles `GEMINI.md` + the MCP server):

```sh
gemini extensions install https://github.com/Sh0ckFR/Universal-Dear-ImGui-Hook
```

- **Or register manually**:

```sh
gemini mcp add universal-imgui-hook python C:/path/to/Universal-Dear-ImGui-Hook/remote/uih_mcp.py
```

**Claude Code:**

```sh
claude mcp add game -- python C:/path/to/Universal-Dear-ImGui-Hook/remote/uih_mcp.py
```

On Linux, use `python3 /path/to/Universal-Dear-ImGui-Hook/remote/uih_mcp.py`. If you changed `config.remotePipe`, append `--pipe <name>`.

**Claude Desktop, Cursor, and other JSON-configured MCP clients:**

```json
{
  "mcpServers": {
    "game": {
      "command": "python",
      "args": ["C:/path/to/Universal-Dear-ImGui-Hook/remote/uih_mcp.py"]
    }
  }
}
```

### 3. Ask the assistant

Start a new session (or run `/mcp` in Claude Code) and talk about the game:

| Prompt | Requires |
| --- | --- |
| *Look at the game and tell me what you see.* | `remoteControl` |
| *Write "Well done!" in the game for 5 seconds.* | `remoteControl` |
| *Walk right to the edge of the platform, then jump.* | `remoteControl` |
| *Click on "New game" in the main menu.* | `remoteControl` |
| *Find my money in memory and set it to 99999.* | `remoteMemory` |
| *Type "gg" in the chat, then wait for the next round to start.* | `aiAdvancedFeatures` |
| *Find my health, keep it at 100, and find a pointer to it that survives a restart.* | `remoteMemory` + `aiAdvancedFeatures` |
| *Find the instruction that takes my health away, disassemble around it, and patch it out.* | `remoteMemory` + `aiAdvancedFeatures` |

## Tool tiers by setting

| Enabled flags | Tools available to the assistant |
| --- | --- |
| `remoteControl` | [Core tools](#core-tools): screenshots, messages, keys, clicks, game info, plus [tools of your own](#tools-of-your-own) |
| `+ remoteMemory` | [Memory tools](#memory-tools) and [Engine tools](#engine-tools) (Unity & Unreal Engine) |
| `+ aiAdvancedFeatures` | [Advanced gameplay tools](#advanced-tools): typing, cursor/drag, screen change wait, game speed, and the *AI Advanced Features* window |
| All three | [Advanced memory & code tools](#advanced-memory-and-code-tools): pointer chains/scans, watch list, hardware breakpoints, disassembler, patches, signatures, and `engine_call` |

## Core tools

| Tool | Effect |
| --- | --- |
| `screenshot` | Captures the current frame without the overlay (max 1280 px wide or high by default) |
| `show_text` | Displays a message banner at the top of the screen for 10 seconds by default |
| `press_key` | Holds keys for a duration (150 ms by default); chords like `right+space` are held together |
| `click` | Clicks at a coordinate from the last screenshot with the left, right, or middle button |
| `game_info` | Reports graphics API, window size, focus, menu state, enabled tool flags, and current game speed |

## Memory tools

Enabled with `remoteControl` + `remoteMemory`, providing Cheat Engine-style memory inspection:

| Tool | Effect |
| --- | --- |
| `memory_find`, `memory_next`, `memory_results` | Scans writable memory (`i8`–`i64`, `f32`, `f64`), narrows by exact value or `changed`, `unchanged`, `increased`, `decreased`, and prints `module+offset` |
| `memory_read`, `memory_write` | Hex dump with decoded scalar/pointer interpretations; writes typed values or raw bytes (including code) |
| `memory_pattern` | Searches for byte patterns with `??` wildcards inside a module (the main executable by default) |
| `memory_modules` | Lists loaded modules with base addresses and sizes |

Addresses accept hex (`0x...`) or `module+offset` (`game.exe+1a2b3c`). With `aiAdvancedFeatures`, pointer chains are also accepted: `[game.exe+1a2b3c]+10` resolves the pointer at `game.exe+1a2b3c` and adds `0x10`.

## Engine tools

Enabled with `remoteControl` + `remoteMemory`. Inspects and modifies objects by class and field name instead of raw addresses:

- **Unity (Mono & IL2CPP)**: locates the scripting runtime dynamically and calls its C API without linking it.
- **Unreal Engine (4.22 – 5.x)**: discovers `GNames`, `GUObjectArray`, and `UObject::ProcessEvent` in memory to read classes, structs, enums, properties, and functions.

| Tool | Effect |
| --- | --- |
| `engine_info` | Engine name, scripting runtime, and version (e.g., Unity 2022.3.10f1 IL2CPP, Unreal Engine 5.3) |
| `engine_classes` | Lists script assemblies (Unity) or packages (Unreal), or filters classes by name |
| `engine_search` | Searches methods/functions and fields/properties across all classes (`Class::Name`, signatures, offsets, exact matches first) |
| `engine_class` | Describes a class: inheritance chain, fields with types/offsets (including static/const/inherited), and methods with parameters |
| `engine_instances` | Lists live instances of a class (memory layout scan on Unity, object array traversal on Unreal) |
| `engine_field` | Reads or writes instance/static fields: numbers, bools, strings, enums, nested structs (`position.x`), object references |
| `engine_call` | Calls a method or function on the game's main thread and returns its result (and out parameters on Unreal). Requires `aiAdvancedFeatures` |
| `engine_dump` | **Unreal**: generates a standalone [C++ SDK header](UNREAL_SDK.md) (`game` packages by default, or `all`) in the temp directory and returns its path |

For example: *Find the player object, tell me its health, and set its speed to 10.*

Unreal identifiers may contain spaces (e.g., Blueprint function `Get Health Ratio`); wrap them in double quotes when using the raw [protocol](../remote/PROTOCOL.md).

## Advanced tools

Enabled with `remoteControl` + `aiAdvancedFeatures`:

| Tool | Effect |
| --- | --- |
| `type_text` | Types Unicode text into chat boxes or text fields; newlines press Enter |
| `mouse_move`, `drag` | Moves the cursor to a screenshot coordinate, or drags between two points while holding a button |
| `wait_for_change` | Waits until a percentage of pixels changes (1% default) or times out — avoids screenshot polling loops |
| `game_speed` | Pauses the game (`0`), slows it down (`0.25`), or restores real time (`1`); while paused, each key/click/wait or `advance_ms` steps the game cleanly while the overlay keeps rendering |

### Advanced memory and code tools

Enabled when `remoteControl`, `remoteMemory`, and `aiAdvancedFeatures` are all `true`:

| Tool | Effect |
| --- | --- |
| `memory_pointer` | Evaluates a pointer chain (`[[game.exe+1a2b]+10]+8`) and shows every dereferenced step |
| `memory_pointer_scan` | Finds module-rooted pointer paths (`[game.exe+offset]+delta`) that survive game restarts |
| `memory_watch`, `memory_freeze` | Manages a labeled watch list; frozen values are rewritten every frame |
| `memory_what_writes` | Uses per-thread hardware breakpoints to report decoded instructions that write (or read) an address, with hit counts |
| `memory_disassemble` | Disassembles x86/x64 instructions (and preceding context) with `module+offset`, raw bytes, exports, and branch/data targets |
| `memory_patch`, `memory_unpatch` | Patches game code (e.g. `nop`) and restores original bytes; unloading the overlay automatically restores all patches |
| `memory_signature` | Generates a unique module byte signature with `??` wildcards over volatile offsets so `memory_pattern` survives game updates |

## The AI Advanced Features window

When `remoteControl` and `aiAdvancedFeatures` are enabled, the example menu shows an **AI Advanced Features** button backed by `uih::DrawAIAdvancedFeatures()`. It provides:

- **Top controls**: live switches to pause assistant input or memory access without rebuilding, plus a game speed control to resume a paused game.
- **Chat**: talk directly to Claude from inside the game via `remote/uih_chat.py` ([guide](AI_CHAT.md)).
- **Activity**: reverse-chronological log of every command the assistant ran and its response.
- **Watch list**: live-updating watched values with inline editing, one-click freeze checkboxes, and an add form.
- **Pointers**: interactive pointer-chain evaluator and pointer scanner with one-click export to the watch list.
- **What writes**: hardware-breakpoint instruction watcher with decoded instructions, hit counts, and surrounding bytes.
- **Patches**: list of active code patches with per-patch and restore-all buttons.
- **Engine** *(Unreal Engine)*:
  - Filterable browser for classes, structs, and enums, plus cross-class **Functions** and **Properties** search.
  - Class inspector showing inheritance, property offsets, enum values, function signatures, and live instances.
  - Live property editor (press Enter to write) and a form to call functions on the game thread.
  - **Dump C++ SDK** button with the generated header path and one-click copy ([details](UNREAL_SDK.md)).

## Tools of your own

Your overlay code can register game-specific tools alongside the built-in ones. Because your code runs inside the game, it can expose high-level actions (like `teleport` or `spawn_item`) directly to the assistant.

`uih::RegisterTool()` takes a tool name, a description, a [JSON Schema](https://json-schema.org/) for its arguments, and a callback. The callback runs on the render thread during the overlay frame and returns text for the assistant:

```cpp
uih::RegisterTool("teleport", "Moves the player to x, y, z in world units, and returns where the player ended up.",
                  R"({"type":"object","properties":{"x":{"type":"number"},"y":{"type":"number"},"z":{"type":"number"}},"required":["x","y","z"]})",
                  [](const std::string& arguments) {
                      Vector3 to{std::stof(uih::ToolArgument(arguments, "x")),
                                 std::stof(uih::ToolArgument(arguments, "y")),
                                 std::stof(uih::ToolArgument(arguments, "z"))};
                      game::LocalPlayer()->SetPosition(to);    // your game's code
                      return "The player is at " + game::LocalPlayer()->Position().ToString();
                  });
```

- `uih::ToolArgument()` parses single fields without pulling in a JSON library.
- Any exception thrown by the callback is returned to the assistant as an error message.
- The example menu registers `example_menu`, which reads and writes its slider and checkbox.
- Custom tools only require `remoteControl`. Assistants discover tools when the session starts; in Claude Code, run `/mcp` to refresh after registering new tools. `python remote/uih_mcp.py check` lists them.
- For C / FFI bindings (`uih_register_tool`), see [From C and other languages](../README.md#from-c-and-other-languages).

## Good to know

<details>
<summary><b>Security</b></summary>

- **Any local program you run can connect to the pipe or socket**, which is why remote control is disabled by default. Other machines cannot connect, nor (on Linux) other OS users. Use it on single-player games only: anti-cheat systems detect injected DLLs.
- With `remoteMemory`, any local program can read and write the game's memory through the pipe or socket; on Linux, this bypasses Yama's `ptrace` restrictions for processes owned by your user.
- Only one game can bind a given pipe or socket name; a second game using the same name logs that remote control is unavailable.
- Pressing `unloadKey` stops the remote control server along with the overlay.

</details>

<details>
<summary><b>Keys, clicks, and focus</b></summary>

- **While you type to an external assistant, the game loses focus.** Keys and clicks then arrive as window messages (or X11 events on Linux), which games using DirectInput or raw input ignore (and on Linux, the overlay menu ignores them too). When focused, clicks move the cursor unless covered by another window. Focus the game window after sending a prompt, or let the assistant play on a second monitor.
- While the overlay menu is open, the game receives no input; the assistant can toggle the menu with `insert`.
- The assistant plays turn by turn (screenshot + a few inputs): great for menus, puzzles, RPGs, and turn-based or paused games, not real-time reflexes.
- On Linux, X11 input uses XTEST (falling back to window events). Native Wayland games receive synthesized Wayland pointer/keyboard events when they next dispatch events; a game frozen with `game_speed 0` does not read events until resumed (timing out after 1 s).
- `type_text` targets text-input boxes (chat, forms); games polling raw keys only see Enter and Tab (use `press_key` for gameplay keys). On Linux, characters absent from the active X11 keymap are temporarily mapped to a free keycode.
- Screenshots of HDR floating-point back buffers (> 10 bits per channel) fail.

</details>

<details>
<summary><b>Memory and code</b></summary>

- Value scans often return multiple copies of a value; change it in-game and run `memory_next` until one address remains.
- `memory_what_writes` uses debug register DR3 on every thread on Windows (visible to attached debuggers or games using DR3). On Linux, it uses kernel `perf_event` hardware breakpoints, which require `kernel.perf_event_paranoid <= 2` (on Ubuntu, run `sudo sysctl kernel.perf_event_paranoid=2` once per boot). Newly spawned threads are attached within 0.5 s.
- `memory_patch` suspends game threads on Windows while ensuring no instruction pointer sits inside the patched range. On Linux, threads keep running and aligned patches up to 8 bytes are written atomically. A thread returning into the middle of patched bytes or JIT-recompiled code can still break or overwrite a patch.
- `memory_disassemble` and `memory_signature` support x86 and x64 only; on ARM64 Linux they report an unsupported CPU, and `memory_patch` does not validate instruction boundaries.

</details>

<details>
<summary><b>Unity and Unreal Engine</b></summary>

- `engine_instances` returns objects of the exact class requested (query subclasses separately). Destroyed Unity objects are filtered out; for plain C# classes without reference/bool fields, recently freed memory may occasionally appear until reused.
- On Unreal Engine, `GNames` and `GUObjectArray` are located heuristically and cross-checked against standard engine objects. Tested on layouts generated from Epic's 4.22–5.8 headers and shipped UE 4.27 games; heavily modified engines or encrypted names/object arrays return an error. Properties of all types can be read; numbers, enums, bools, names, structs, and object references can be written (not strings, arrays, or maps).
- `UObject::ProcessEvent` is located by decoding x86, x64, or ARM64 virtual functions checking `FUNC_Native`, then verified by calling `KismetMathLibrary::Add_IntInt`. Supported call arguments: numbers, bools, enums, names, strings, structs, and objects (not delegates, arrays, maps, or sets). Faults inside game code are caught safely on Linux and MSVC Windows builds.
- `engine_call` marshals execution onto the game's main thread (window thread on Windows, X event thread on Linux) with a 10 s timeout during freezes or loading screens. On Unity, structs cannot be passed as arguments.
- Only one instance of the hook runs per process: injecting a second DLL built with this library waits until the first is unloaded.

</details>

## Custom clients

To build your own client instead of using `remote/uih_mcp.py`, see the text-based line protocol documented in [remote/PROTOCOL.md](../remote/PROTOCOL.md).
