---
name: game-remote-control
description: >-
  Control, test, and inspect a single-player game through the Universal-Dear-ImGui-Hook
  MCP server (universal-imgui-hook): inject the DLL, capture frames, send input, control
  game speed, scan/freeze memory, disassemble/patch code, and explore Unity or Unreal
  Engine objects and C++ SDKs.
---

# Game Remote Control Workflow

Use this skill when the user wants to connect Antigravity or Gemini to a running single-player game via Universal-Dear-ImGui-Hook.

## 1. Verify or Load the Hook

1. Call `game_info` from the `universal-imgui-hook` MCP server (or run `python remote/uih_mcp.py check` in a terminal).
2. If no game answers:
   - Ensure the game is running with a remote-enabled build (`-remote`, `-memory`, `-advanced`, or `-ai` release variant, or built with `-DUIH_EXAMPLE_VARIANT=ai`).
   - **Windows**: inject the matching architecture DLL (`x64` or `Win32`) with:
     ```sh
     python remote/uih_mcp.py inject game.exe path/to/Universal-ImGui-Hook-msvc-x64-ai.dll
     ```
     Or place it next to the game executable renamed to `dinput8.dll`.
   - **Linux**: launch with `LD_PRELOAD=/path/to/Universal-ImGui-Hook.so ./game`.
3. Re-check with `game_info`. Note which tool tiers are active (`memory tools`, `advanced tools`).

## 2. Visual Gameplay Loop

1. Call `screenshot` to inspect the current frame (captured cleanly without the overlay).
2. If `overlay menu open: True`, send `press_key` with `key: "insert"` before sending gameplay keys or clicks.
3. Use `show_text` to display concise status banners to the player at the top of the screen.
4. For real-time games, pause with `game_speed(speed=0)` while planning; input calls (`press_key`, `click`, `type_text`, `drag`, `wait_for_change`) automatically advance the game during their duration and pause again afterwards. Restore real time with `game_speed(speed=1)`.

## 3. Unity & Unreal Engine Inspection (Prefer Over Raw Memory)

When `memory tools: on`, always check `engine_info` first:

1. Call `engine_info` to detect Unity (Mono/IL2CPP) or Unreal Engine 4/5.
2. Discover types via `engine_classes` (start with `Assembly-CSharp` on Unity, or `/Script/<game>` and `/Game/` on Unreal) or search across all classes with `engine_search`.
3. Inspect a class layout with `engine_class`, find live instances with `engine_instances`, and read/write fields by name with `engine_field`.
4. With `advanced tools: on`, call methods/functions on the game thread via `engine_call`.
5. On Unreal Engine, export a standalone single-header C++17 trainer SDK using `engine_dump`.

## 4. Memory Scanning, Breakpoints & Live Patching

When no supported engine is detected (or for low-level reverse engineering):

1. **Locate values**: `memory_find` → change the value in-game → `memory_next` → `memory_results`.
2. **Persist across restarts**: `memory_pointer_scan` to find a module-rooted chain (`[game.exe+offset]+delta`), verify with `memory_pointer`.
3. **Watch & freeze**: `memory_watch(action="add", ...)` and `memory_freeze(id=..., value=...)`.
4. **Find writing code & patch safely**:
   - `memory_what_writes(action="start", address=...)` → trigger the change → `memory_what_writes(action="results")` → `memory_what_writes(action="stop")`.
   - Inspect surrounding instructions with `memory_disassemble(address=..., before=10, count=20)`.
   - Generate an update-proof pattern with `memory_signature(address=...)`.
   - Patch with `memory_patch` and restore anytime with `memory_unpatch`.
