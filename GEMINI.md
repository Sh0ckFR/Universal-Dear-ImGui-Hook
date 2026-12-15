# Universal-Dear-ImGui-Hook

Universal Dear ImGui overlay and MCP remote-control library for DirectX (9, 9Ex, 10, 11, 12), Vulkan, and OpenGL games on Windows and Linux.

## Project conventions

- **One binary, zero dependencies**: the library ships as a single `.dll` or `.so` with vendored third-party code (`third_party/`) and static runtimes. Scripts in `remote/` use Python 3.8+ standard library only.
- **Keep both build systems in sync**: any new source file in `src/`, `example/`, or `tests/` must be added to both `CMakeLists.txt` and the corresponding Visual Studio project in `vs/` (verified by `python tests/check_sources.py`).
- **Verify Markdown changes**: run `python tests/check_docs.py` after editing any `.md` file.
- See [CONTRIBUTING.md](CONTRIBUTING.md) and [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for full architecture and testing guidelines.

## Using the game MCP server (`remote/uih_mcp.py`)

When connected to a single-player game via the `universal-imgui-hook` MCP server:

- Single-player games and your own software only — never inject into games with anti-cheat.
- Call `game_info` first to check graphics API, focus, menu state, and enabled tool tiers (`memory`, `advanced`).
- Take a `screenshot` before acting and after acting; close the overlay menu (`press_key` with `"insert"`) before sending gameplay input.
- Prefer `engine_info` / `engine_*` tools on Unity and Unreal Engine games before falling back to raw `memory_*` scanning.
