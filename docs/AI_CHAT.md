# Talk to an AI assistant from the game

Chat with [Claude Code](https://claude.com/claude-code) or [Gemini CLI](https://github.com/google-gemini/gemini-cli) in a window drawn over the game: ask what it sees, or tell it what to do. It looks at the game, plays it, reads or changes its memory, and streams answers into the chat as it works.

```mermaid
flowchart LR
    A["Chat tab of the<br/>AI Advanced Features window"] -- "your messages" --> B["remote/uih_chat.py<br/>(the bridge)"]
    B -- "claude -p or gemini -p" --> C["Claude Code / Gemini CLI"]
    C -- "game tools" --> D["remote/uih_mcp.py"]
    D -- "screenshots, keys,<br/>clicks, memory" --> E["The library in the game"]
    B -- "the answers" --> A
```

> [!IMPORTANT]
> **Single-player games only.** Anti-cheat systems detect injected DLLs and can ban your account. While the remote control is on, any program running on your machine can control the game, and with `remoteMemory`, read and write its memory.

## What you need

| Requirement | Details |
| --- | --- |
| **Claude Code or Gemini CLI** | [Claude Code](https://claude.com/claude-code) (`claude`) or [Gemini CLI](https://github.com/google-gemini/gemini-cli) (`gemini`) installed and signed in on your `PATH`. |
| **Python** | 3.8 or newer, from [python.org](https://www.python.org) on Windows. Standard library only (nothing to install with `pip`). The commands below use `python`; on Linux, use `python3`. |
| **This repository** | Cloned, to run the scripts in `remote/` (and to build the library if you do not use a prebuilt release). |
| **A single-player game** | Anti-cheat systems detect injected DLLs. |

## Step 1: get the library with the chat on

Download the `-ai` library from a [release](https://github.com/Sh0ckFR/Universal-Dear-ImGui-Hook/releases) that matches the game's architecture, such as `Universal-ImGui-Hook-msvc-x64-ai.dll` (see [Quick start](../README.md#quick-start)): it ships with the settings below already enabled. The `-advanced` variant enables the chat as well, without memory access.

Or build it yourself. Either configure CMake with `-DUIH_EXAMPLE_VARIANT=ai` (or `advanced` without memory access), or edit `example/config.cpp`:

```cpp
config.remoteControl = true;        // the game can be controlled through a local pipe or socket
config.remoteMemory = true;         // optional: Claude can read and change the game's memory
config.aiAdvancedFeatures = true;   // the AI Advanced Features window and its chat
```

Then build as described in [Building](../README.md#building): `build/vs/x64/Release/Universal-ImGui-Hook.dll` on Windows (`build/vs/x86/Release/` for Win32), `build/linux/Universal-ImGui-Hook.so` on Linux.

## Step 2: load the library into the game

**Windows**: load the DLL into the game by any method. If it is already loaded with your own injector or as `dinput8.dll` next to the game's executable, skip to the check below. Otherwise, start the game, wait for its window, then run this from the repository root:

```sh
python remote/uih_mcp.py inject game.exe build/vs/x64/Release/Universal-ImGui-Hook.dll
```

`game.exe` is the process name shown in the Task Manager (*Details* tab), or its PID. Target the process that shows the game window, not its launcher. `inject` only loads the DLL and exits.

**Linux**: start the game with the library preloaded:

```sh
LD_PRELOAD=$PWD/build/linux/Universal-ImGui-Hook.so /path/to/game
```

The socket opens on the overlay's first frame, in the process that draws it, not in wrapper scripts that also inherit `LD_PRELOAD`.

**Verify the connection.** The overlay appears with the menu open when loaded. To confirm the game answers on its pipe or socket:

```sh
python remote/uih_mcp.py check
```

```text
The game answers on universal-imgui-hook. Graphics API: Vulkan, window 1024x768, keyboard focus: True, overlay menu open: True, memory tools: on, advanced tools: on.
```

Add `--pipe <name>` if you changed `config.remotePipe`.

## Step 3: start the bridge

In a terminal opened in the repository (keep it open while you play):

```sh
python remote/uih_chat.py                     # auto-detects claude, then gemini
python remote/uih_chat.py --assistant gemini  # explicitly use Gemini CLI
```

It prints `Connected` once it finds the game. You can start it before or after the game, in any order: it waits for the game and reconnects automatically after a restart.

> [!NOTE]
> You do not need to run `remote/uih_mcp.py` manually for the chat: the bridge passes it to Claude Code or Gemini CLI, which connects to it automatically. Run without arguments, `uih_mcp.py` is an MCP server waiting for a client on stdin.

## Step 4: chat

In the game, press `INSERT` to open the menu, click **AI Advanced Features**, and stay on the **Chat** tab. The top of the tab shows **Claude is listening** in green. Type a message and press Enter:

- *What do you see?*
- *Find my health and keep it at 100.*
- *Walk to the door and open it.*
- *Type "gg" in the game's chat.*
- *Why can't I buy this item?*

Claude streams its responses as it works, and the *Claude is working* indicator shows which tool it is calling. **Stop** interrupts the current answer, and **New conversation** resets the context.

When Claude needs to play, it closes the overlay menu so the game receives keyboard and mouse input. Its messages then appear as a banner at the top of the screen, and pressing `INSERT` brings the chat back.

## Bridge options

| Option | Default | Effect |
| --- | --- | --- |
| `--assistant <name>` | `auto` | `auto` (picks `claude`, then `gemini`), `claude`, or `gemini` |
| `--pipe <name>` | `universal-imgui-hook` | Matches `config.remotePipe` if you changed it |
| `--model <model>` | CLI default | Model name (e.g., `sonnet`/`opus` for Claude Code, `gemini-2.5-pro` for Gemini CLI) |
| `--claude <path>` | `claude` on `PATH` | Path to the Claude Code executable |
| `--gemini <path>` | `gemini` on `PATH` | Path to the Gemini CLI executable |

<details>
<summary>How the bridge runs Claude Code and Gemini CLI</summary>

- **Claude Code**: runs headless (`claude -p`) with `--input-format stream-json --output-format stream-json`, `--strict-mcp-config`, and `--tools ""` so only `remote/uih_mcp.py` tools are available (no shell or file access). It stays alive across turns in an isolated temporary directory (`uih-chat-claude`).
- **Gemini CLI**: runs headless (`gemini -p`) with `--output-format stream-json --yolo --allowed-mcp-server-names uih-game` and `--resume` across turns inside an isolated temporary directory (`uih-chat-gemini`) whose `.gemini/settings.json` registers only `uih-game` and excludes built-in shell/file tools.
- Because each backend runs from its own temp folder, none of your project `CLAUDE.md` or `GEMINI.md` files interfere with gameplay.

</details>

## Troubleshooting

| Symptom | Solution |
| --- | --- |
| `INSERT` shows nothing | The library is not loaded in the game process: inject it into the process that owns the game window, matching its architecture (x64 DLL for a 64-bit game). Some launchers spawn the game as a child process (for example, Godot's `_console.exe`). |
| Bridge stays on `Waiting for the game` | Same as above, or `config.remoteControl` is `false`, or another game already holds the pipe: close it, or assign each game its own `remotePipe` and `--pipe`. |
| `The game refuses the chat` | `config.aiAdvancedFeatures` is `false`: enable it and rebuild, or use an `-advanced` or `-ai` release build. |
| **Claude is not connected** in the chat | `remote/uih_chat.py` is not running, or uses a different `--pipe` name. |
| `Claude Code` or `Gemini CLI is not on the PATH` | Install the CLI, or pass its location with `--claude` or `--gemini`. |
| `Claude Code failed` / `Gemini CLI failed` | Run `claude` or `gemini` once in a terminal and complete sign-in. |
| Assistant cannot press keys or read memory | The switches at the top of the **AI Advanced Features** window are off, or `config.remoteMemory` is `false`. |

## See also

- [MCP server, built-in tools & custom tools](MCP.md)
- [Unreal Engine C++ SDK generator](UNREAL_SDK.md)
- [Raw pipe/socket protocol](../remote/PROTOCOL.md)
- [Back to README](../README.md)
