# C++ SDK of an Unreal Engine game

Calling `engine_dump` (via [MCP](MCP.md#engine-tools)) or clicking **Dump C++ SDK** in the **Engine** tab of the *AI Advanced Features* window exports the running Unreal Engine game's classes, structs, enums, and functions into a single self-contained C++17 header — for example `%TEMP%\MyGame-SDK-5.3-20261127-164021.hpp` — and returns its full path.

The generated header requires **zero external dependencies**: neither Unreal Engine headers nor Universal-Dear-ImGui-Hook itself. Include it directly in your own C++17 trainer DLL compiled with MSVC, MinGW-w64, GCC, or Clang.

## How the generated header works

- **Automatic runtime discovery**: `uesdk::WaitForInit()` locates `GNames`, `GUObjectArray`, and `UObject::ProcessEvent` on every launch and verifies that the target process matches the dumped build. If initialization fails, `uesdk::LastError()` explains why.
- **Property accessors & function wrappers**: every property is exposed as a typed accessor (`player->Health()`) that reads and writes game memory directly, and every function as a wrapper (`player->Heal(50)`) with `out` parameters passed by reference. Offsets are re-resolved by name if they differ from the dump. Always re-query objects before using them, as the game frees destroyed actors.
- **Object lookup**: `uesdk::Instances<SDK::APlayer>()`, `uesdk::FirstInstance<SDK::APlayer>()`, `uesdk::FindObject()`, and `SDK::APlayer::StaticClass()`.
- **Game-thread execution**: Unreal functions must run on the game thread. `uesdk::GameThread::Run()` executes a lambda there synchronously; `Post()` queues it asynchronously. With MSVC builds, a fault inside game code returns `false` instead of crashing the game.
- **Clean unload**: call `uesdk::Shutdown()` before unloading your DLL.

## Example trainer DLL

```cpp
#include "MyGame-SDK-5.3-20261127-164021.hpp"

DWORD WINAPI Trainer(void* module) {
    if (!uesdk::WaitForInit(30000))
        return 1;  // uesdk::LastError() says why
    while (!(GetAsyncKeyState(VK_END) & 1)) {
        for (SDK::APlayerCharacter_C* player : uesdk::Instances<SDK::APlayerCharacter_C>())
            player->Health() = player->Health_Max();  // infinite health
        if (GetAsyncKeyState(VK_F5) & 1)
            uesdk::GameThread::Run([] {
                if (auto* player = uesdk::FirstInstance<SDK::APlayerCharacter_C>()) {
                    SDK::FVector at = player->K2_GetActorLocation();
                    at.Z() += 500;
                    SDK::FHitResult hit{};  // an out parameter
                    player->K2_SetActorLocation(at, false, hit, true);
                }
            });
        Sleep(100);
    }
    uesdk::Shutdown();
    FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
}

BOOL WINAPI DllMain(HMODULE module, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH)
        CloseHandle(CreateThread(nullptr, 0, Trainer, module, 0, nullptr));
    return TRUE;
}
```

## Notes and limitations

- **Naming conventions**: identifiers follow Unreal's C++ conventions. Spaces become underscores (`Health Max` becomes `Health_Max()`), and Blueprint classes receive standard prefixes (`A` for actors, `U` for other `UObject`s, `F` for structs).
- **Type mapping**: mapped directly to C++ types for numbers, bools (bitfields via `BitRef`), enums, names, strings, objects, classes, weak pointers, arrays, and structs. Delegates, `FText`, maps, and sets are represented as opaque byte blocks of their exact size.
- **Package scope**: by default, `engine_dump` emits the game's own packages plus the engine types they reference. Passing `all` dumps every package (several megabytes, which takes longer to compile).
- **Game updates**: dump the SDK again after a game patch — the generated header refuses to attach to a different build.
- **Linux**: the header works identically on Linux, except `uesdk::GameThread`, which is unavailable; invoke Unreal functions from a hook on the game's own thread instead.

## See also

- [Engine tools & MCP reference](MCP.md#engine-tools)
- [Back to README](../README.md)
