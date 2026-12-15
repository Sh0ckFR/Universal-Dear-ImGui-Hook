# Universal-Dear-ImGui-Hook MCP Guidelines

- Use these tools only on single-player games and the user's own software. Never inject into games protected by anti-cheat systems.
- Call `game_info` first to verify the graphics API, window size, focus, menu state, and whether `memory` and `advanced` tools are enabled.
- Take a `screenshot` before acting and another after acting to verify the result; the game continues running between tool calls.
- While the overlay menu is open (`overlay menu open: True`), the game receives no keyboard or mouse input. Close it with `press_key` (`"insert"`) before sending gameplay input.
- Prefer `wait_for_change` over tight `screenshot` polling loops, and use `game_speed` (`0` to pause, `0.25` to slow down) when you need time to think in real-time games.
- On Unity and Unreal Engine games, check `engine_info` before raw memory scanning: inspecting classes, live instances, and fields by name is faster and safer than scanning raw bytes.
- Never leave broken code patches behind; restore patches with `memory_unpatch` when testing.
