# The sanitizers slow the remote scenarios several times over.
if(UIH_SANITIZE)
    set(UIH_TEST_TIMEOUT 300)
else()
    set(UIH_TEST_TIMEOUT 120)
endif()

function(uih_add_host_test name)
    add_test(NAME ${name} COMMAND uih_host ${ARGN})
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT ${UIH_TEST_TIMEOUT} RUN_SERIAL TRUE)
endfunction()

# The C++ SDK that `engine dump` writes of the fake Unreal game, in the
# directory sdk<generation>: `dump_test` copies it there, then tests/sdk is
# built against it by the compiler of this build, as a DLL of a user is, and
# uih_host --sdk-test runs it against the same fake game.
get_property(UIH_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(UIH_MULTI_CONFIG)
    set(UIH_SDK_CONFIG $<CONFIG>)
elseif(CMAKE_BUILD_TYPE)
    set(UIH_SDK_CONFIG ${CMAKE_BUILD_TYPE})
else()
    set(UIH_SDK_CONFIG Release)
endif()
function(uih_add_sdk_test generation dump_test api)
    set(dir ${CMAKE_CURRENT_BINARY_DIR}/sdk${generation})
    file(MAKE_DIRECTORY ${dir})
    set(generator --build-generator ${CMAKE_GENERATOR})
    if(CMAKE_GENERATOR_PLATFORM)
        list(APPEND generator --build-generator-platform ${CMAKE_GENERATOR_PLATFORM})
    endif()
    if(CMAKE_GENERATOR_TOOLSET)
        list(APPEND generator --build-generator-toolset ${CMAKE_GENERATOR_TOOLSET})
    endif()
    if(CMAKE_MAKE_PROGRAM AND NOT UIH_MULTI_CONFIG)
        list(APPEND generator --build-makeprogram ${CMAKE_MAKE_PROGRAM})
    endif()
    add_test(NAME sdk${generation}_build
             COMMAND ${CMAKE_CTEST_COMMAND} --build-and-test ${CMAKE_CURRENT_SOURCE_DIR}/sdk ${dir}/build ${generator}
                     --build-config ${UIH_SDK_CONFIG} --build-noclean
                     --build-options -DCMAKE_BUILD_TYPE=${UIH_SDK_CONFIG} -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
                                     -DUIH_SDK_DIR=${dir} -DUIH_SDK_OUTPUT=${dir}/out)
    set_tests_properties(${dump_test} PROPERTIES FIXTURES_SETUP sdk${generation}_header)
    set_tests_properties(sdk${generation}_build PROPERTIES TIMEOUT 600 SKIP_REGULAR_EXPRESSION UIH_SDK_SKIPPED
                         FIXTURES_REQUIRED sdk${generation}_header FIXTURES_SETUP sdk${generation}_library)
    if(WIN32)
        set(library ${dir}/out/uih_sdk_test.dll)
    else()
        set(library ${dir}/out/uih_sdk_test.so)
    endif()
    uih_add_host_test(sdk${generation}_run --api ${api} --unreal ${generation} --sdk-test ${library})
    set_tests_properties(sdk${generation}_run PROPERTIES FIXTURES_REQUIRED sdk${generation}_library)
    # The fake game keeps its strings for the life of the process, as a game does.
    if(UIH_SANITIZER_OPTIONS)
        set_tests_properties(sdk${generation}_run PROPERTIES ENVIRONMENT "${UIH_SANITIZER_OPTIONS}")
    endif()
endfunction()

# A fake Unity scripting runtime for the engine commands of the remote control,
# under the names of Mono's and IL2CPP's libraries, each in its own directory.
add_library(uih_fake_mono SHARED fake_unity.cpp)
add_library(uih_fake_il2cpp SHARED fake_unity.cpp)
target_compile_definitions(uih_fake_il2cpp PRIVATE UIH_FAKE_IL2CPP)
if(WIN32)
    set_target_properties(uih_fake_mono PROPERTIES OUTPUT_NAME mono-2.0-bdwgc PREFIX "")
else()
    set_target_properties(uih_fake_mono PROPERTIES OUTPUT_NAME monobdwgc-2.0)
endif()
set_target_properties(uih_fake_il2cpp PROPERTIES OUTPUT_NAME GameAssembly PREFIX "")
foreach(fake mono il2cpp)
    set_target_properties(uih_fake_${fake} PROPERTIES
                          RUNTIME_OUTPUT_DIRECTORY $<1:${CMAKE_CURRENT_BINARY_DIR}/fake_${fake}>
                          LIBRARY_OUTPUT_DIRECTORY $<1:${CMAKE_CURRENT_BINARY_DIR}/fake_${fake}>)
endforeach()

if(WIN32)
    add_executable(uih_host host.cpp host_vulkan.cpp c_api.c fake_unreal.cpp)
    target_link_libraries(uih_host PRIVATE uih minhook d3d9 d3d10 d3d11 d3d12 dxgi dcomp opengl32 dinput8 dxguid)
    target_compile_definitions(uih_host PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

    # A controller the tests drive, in its own directory so that only the
    # gamepad scenario loads it in place of the system xinput1_4.dll.
    add_library(uih_fake_xinput SHARED fake_xinput.cpp fake_xinput.def)
    set_target_properties(uih_fake_xinput PROPERTIES OUTPUT_NAME xinput1_4 PREFIX ""
                          RUNTIME_OUTPUT_DIRECTORY $<1:${CMAKE_CURRENT_BINARY_DIR}/fake_xinput>)
    if(MINGW)
        target_link_options(uih_fake_xinput PRIVATE -Wl,--enable-stdcall-fixup)
    endif()

    # NVIDIA Streamline, for the streamline scenario only.
    add_library(uih_fake_streamline SHARED fake_streamline.cpp)
    set_target_properties(uih_fake_streamline PROPERTIES OUTPUT_NAME sl.interposer PREFIX ""
                          RUNTIME_OUTPUT_DIRECTORY $<1:${CMAKE_CURRENT_BINARY_DIR}/fake_streamline>)
    target_compile_definitions(uih_fake_streamline PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(uih_fake_streamline PRIVATE dxgi)

    # Not a CTest scenario: runs a game given on its command line, see the CI.
    add_executable(uih_game game.cpp)
    target_compile_definitions(uih_game PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

    uih_add_host_test(d3d9 --api d3d9)
    uih_add_host_test(d3d9ex --api d3d9ex)
    uih_add_host_test(d3d10 --api d3d10)
    uih_add_host_test(d3d11 --api d3d11)
    uih_add_host_test(d3d11_early --api d3d11 --inject-at 0)
    uih_add_host_test(d3d11_scale --api d3d11 --scale 2)
    uih_add_host_test(d3d12 --api d3d12)
    uih_add_host_test(d3d12_decoy --api d3d12 --decoy-queue)
    uih_add_host_test(d3d12_decoy_early --api d3d12 --decoy-queue --inject-at 0)
    uih_add_host_test(d3d12_remove_device --api d3d12 --remove-device --capture)
    uih_add_host_test(vulkan --api vulkan)
    uih_add_host_test(vulkan_early --api vulkan --inject-at 0)
    uih_add_host_test(vulkan_transfer_only --api vulkan --transfer-only --capture)
    # The swap chain was created before the hook, and the host ignores VK_SUBOPTIMAL_KHR.
    uih_add_host_test(vulkan_ignore_suboptimal --api vulkan --ignore-suboptimal --capture)
    uih_add_host_test(vulkan_second_window_shared --api vulkan --second-window --shared-device)
    # Frames of the overlay are still in flight when it moves to the other swap chain.
    uih_add_host_test(d3d12_second_window_shared --api d3d12 --second-window --shared-device --gpu-latency 50)
    uih_add_host_test(d3d11_composition --api d3d11 --composition --capture)
    uih_add_host_test(d3d12_composition --api d3d12 --composition --capture)
    uih_add_host_test(opengl --api opengl)
    foreach(api d3d9 d3d9ex d3d10 d3d11 d3d12 vulkan opengl)
        uih_add_host_test(${api}_resize --api ${api} --resize --capture)
        uih_add_host_test(${api}_reload --api ${api} --reload --capture)
        uih_add_host_test(${api}_second_window --api ${api} --second-window)
        uih_add_host_test(${api}_capture_frame --api ${api} --capture-frame)
        # More textures than CreateTexture() accepts, all drawn.
        uih_add_host_test(${api}_textures --api ${api} --textures 300 --capture)
        # Skipped unless UIH_TEST_FULLSCREEN is set: it changes the display mode.
        uih_add_host_test(${api}_fullscreen --api ${api} --fullscreen)
    endforeach()
    uih_add_host_test(remove --api d3d11 --remove)
    uih_add_host_test(own_hooks_before --api d3d11 --own-hooks before)
    uih_add_host_test(own_hooks_after --api d3d11 --own-hooks after)
    uih_add_host_test(remote --api d3d11 --remote)
    uih_add_host_test(remote_memory --api d3d11 --remote-memory)
    uih_add_host_test(remote_advanced --api d3d11 --remote-advanced)
    # The objects of a Unity game, on the fake runtime; calls need aiAdvancedFeatures.
    uih_add_host_test(remote_mono --api d3d11 --remote-advanced --engine $<TARGET_FILE:uih_fake_mono>)
    uih_add_host_test(remote_il2cpp --api d3d11 --remote-advanced --engine $<TARGET_FILE:uih_fake_il2cpp>)
    uih_add_host_test(remote_mono_memory --api d3d11 --remote-memory --engine $<TARGET_FILE:uih_fake_mono>)
    # The objects of an Unreal Engine 5.8 and 4.22 game, laid out in the host.
    uih_add_host_test(remote_unreal5 --api d3d11 --remote-memory --unreal 5 --dump-sdk ${CMAKE_CURRENT_BINARY_DIR}/sdk5/uih_sdk.hpp)
    uih_add_host_test(remote_unreal4 --api d3d11 --remote-advanced --unreal 4 --dump-sdk ${CMAKE_CURRENT_BINARY_DIR}/sdk4/uih_sdk.hpp)
    # A library built against the SDK of each, calling the fake game's functions.
    uih_add_sdk_test(5 remote_unreal5 d3d11)
    uih_add_sdk_test(4 remote_unreal4 opengl)
    uih_add_host_test(remote_c_api --api d3d11 --remote --c-api)
    # Recovery from a crash of the overlay needs structured exception handling.
    if(MSVC)
        foreach(api d3d9 d3d10 d3d11 d3d12 vulkan opengl)
            uih_add_host_test(${api}_fault --api ${api} --fault access)
            uih_add_host_test(${api}_fault_draw --api ${api} --fault draw)
        endforeach()
        uih_add_host_test(d3d11_fault_exception --api d3d11 --fault exception)
    endif()
    uih_add_host_test(d3d11_resubclass --api d3d11 --reload --resubclass)
    uih_add_host_test(opengl_recreate_context --api opengl --recreate-context --capture)
    uih_add_host_test(opengl_then_d3d11 --api opengl --switch-api d3d11)
    uih_add_host_test(d3d9_then_d3d11 --api d3d9 --switch-api d3d11)
    uih_add_host_test(d3d11_then_d3d9 --api d3d11 --switch-api d3d9)
    uih_add_host_test(d3d11_then_d3d12 --api d3d11 --switch-api d3d12)
    uih_add_host_test(d3d12_then_d3d11 --api d3d12 --switch-api d3d11)
    uih_add_host_test(d3d10_then_d3d11 --api d3d10 --switch-api d3d11)
    uih_add_host_test(d3d11_then_vulkan --api d3d11 --switch-api vulkan)
    uih_add_host_test(d3d12_then_opengl --api d3d12 --switch-api opengl)
    uih_add_host_test(d3d11_d3d12_present_race --api d3d11 --present-race d3d12)
    uih_add_host_test(opengl_bound_framebuffer --api opengl --bound-framebuffer --capture)
    foreach(api d3d9 d3d11 d3d12 vulkan opengl)
        uih_add_host_test(${api}_slow_frame --api ${api} --slow-frame 2500)
        uih_add_host_test(${api}_stuck_frame --api ${api} --slow-frame 6000)
    endforeach()
    foreach(api d3d11 opengl)
        uih_add_host_test(${api}_render_thread --api ${api} --render-thread)
    endforeach()
    uih_add_host_test(input_raw --api d3d11 --input raw)
    uih_add_host_test(input_directinput --api d3d11 --input directinput)
    uih_add_host_test(gamepad --api d3d11 --gamepad $<TARGET_FILE:uih_fake_xinput>)
    uih_add_host_test(d3d12_streamline --api d3d12 --streamline $<TARGET_FILE:uih_fake_streamline>)

    # Back buffers storing linear values: the overlay colors must come out unchanged.
    uih_add_host_test(d3d9_srgb --api d3d9 --format srgb --capture)
    uih_add_host_test(d3d10_srgb --api d3d10 --format srgb --capture)
    uih_add_host_test(d3d11_srgb --api d3d11 --format srgb --capture)
    uih_add_host_test(d3d11_float --api d3d11 --format float --capture)
    uih_add_host_test(d3d12_float --api d3d12 --format float --capture)
    uih_add_host_test(d3d12_hdr10 --api d3d12 --format hdr10 --capture --inject-at 0)
    uih_add_host_test(d3d12_hdr10_off --api d3d12 --format hdr10 --hdr-off --capture --inject-at 0)
    uih_add_host_test(d3d11_c_api --api d3d11 --c-api --capture)
    # The measure only runs: the CI renders without a GPU.
    uih_add_host_test(d3d11_bench --api d3d11 --bench 200)
    uih_add_host_test(vulkan_srgb --api vulkan --format srgb --capture)
    uih_add_host_test(vulkan_srgb_early --api vulkan --format srgb --capture --inject-at 0 --settle 3000)
    uih_add_host_test(opengl_srgb --api opengl --format srgb --capture)

    if(TARGET uih_example)
        uih_add_host_test(dll_d3d11 --api d3d11 --dll $<TARGET_FILE:uih_example>)
        uih_add_host_test(dll_vulkan --api vulkan --dll $<TARGET_FILE:uih_example>)
        uih_add_host_test(dll_opengl --api opengl --dll $<TARGET_FILE:uih_example>)
        uih_add_host_test(dll_d3d9 --api d3d9 --dll $<TARGET_FILE:uih_example>)
        uih_add_host_test(dll_proxy --proxy $<TARGET_FILE:uih_example>)
        uih_add_host_test(dll_reload --api d3d11 --dll $<TARGET_FILE:uih_example> --reload)
        uih_add_host_test(dll_resubclass --api d3d11 --dll $<TARGET_FILE:uih_example> --resubclass --reload)

        # The DLL under the name a game loads it as a proxy.
        set(UIH_PROXY_DLL ${CMAKE_CURRENT_BINARY_DIR}/proxy/dinput8.dll)
        add_custom_target(uih_proxy_dll ALL
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:uih_example> ${UIH_PROXY_DLL}
            DEPENDS uih_example)
        uih_add_host_test(dll_proxy_reload --api d3d11 --dll ${UIH_PROXY_DLL} --reload)
    endif()
else()
    pkg_check_modules(UIH_HOST REQUIRED IMPORTED_TARGET x11 xtst gl egl)

    # The host does not link the hook: the tests preload the example library.
    add_executable(uih_host host_linux.cpp host_vulkan.cpp fake_unreal.cpp)
    target_include_directories(uih_host PRIVATE ${UIH_THIRD_PARTY}/vulkan/include)
    target_compile_definitions(uih_host PRIVATE VK_NO_PROTOTYPES)
    target_link_libraries(uih_host PRIVATE PkgConfig::UIH_HOST Threads::Threads ${CMAKE_DL_LIBS})

    # A native Wayland application, built when the Wayland development files
    # are installed. Its tests run in Weston with tests/wayland.sh.
    pkg_check_modules(UIH_WAYLAND IMPORTED_TARGET wayland-client wayland-egl)
    pkg_get_variable(UIH_WAYLAND_PROTOCOLS wayland-protocols pkgdatadir)
    find_program(UIH_WAYLAND_SCANNER wayland-scanner)
    if(UIH_WAYLAND_FOUND AND UIH_WAYLAND_PROTOCOLS AND UIH_WAYLAND_SCANNER)
        set(xdg_shell ${UIH_WAYLAND_PROTOCOLS}/stable/xdg-shell/xdg-shell.xml)
        set(generated ${CMAKE_CURRENT_BINARY_DIR}/wayland)
        file(MAKE_DIRECTORY ${generated})
        add_custom_command(OUTPUT ${generated}/xdg-shell-client-protocol.h ${generated}/xdg-shell-protocol.c
            COMMAND ${UIH_WAYLAND_SCANNER} client-header ${xdg_shell} ${generated}/xdg-shell-client-protocol.h
            COMMAND ${UIH_WAYLAND_SCANNER} private-code ${xdg_shell} ${generated}/xdg-shell-protocol.c
            DEPENDS ${xdg_shell})
        add_executable(uih_host_wayland host_wayland.cpp host_vulkan.cpp ${generated}/xdg-shell-protocol.c ${generated}/xdg-shell-client-protocol.h)
        target_include_directories(uih_host_wayland PRIVATE ${UIH_THIRD_PARTY}/vulkan/include ${generated})
        target_compile_definitions(uih_host_wayland PRIVATE VK_NO_PROTOTYPES)
        target_link_libraries(uih_host_wayland PRIVATE PkgConfig::UIH_WAYLAND PkgConfig::UIH_HOST Threads::Threads ${CMAKE_DL_LIBS})
    endif()

    if(TARGET uih_example)
        set(UIH_PRELOAD $<TARGET_FILE:uih_example>)
        set(UIH_SANITIZER_OPTIONS)
        if(UIH_SANITIZE)
            # The sanitizer runtime must be loaded before the library it checks.
            execute_process(COMMAND ${CMAKE_CXX_COMPILER} -print-file-name=libasan.so
                            OUTPUT_VARIABLE UIH_ASAN_RUNTIME OUTPUT_STRIP_TRAILING_WHITESPACE)
            set(UIH_PRELOAD ${UIH_ASAN_RUNTIME}:${UIH_PRELOAD})
            # No leak check: the host leaves its X11 and GPU objects to the end of the process.
            set(UIH_SANITIZER_OPTIONS
                "ASAN_OPTIONS=detect_leaks=0"
                "UBSAN_OPTIONS=print_stacktrace=1")
        endif()

        function(uih_add_preload_test name)
            uih_add_host_test(${name} ${ARGN})
            set_tests_properties(${name} PROPERTIES ENVIRONMENT "LD_PRELOAD=${UIH_PRELOAD};UIH_DEBUG=1;${UIH_SANITIZER_OPTIONS}")
        endfunction()

        uih_add_preload_test(preload_glx --api opengl)
        uih_add_preload_test(preload_glx_lookup --api opengl --lookup)
        uih_add_preload_test(preload_egl --api opengl --egl)
        uih_add_preload_test(preload_egl_lookup --api opengl --egl --lookup)
        uih_add_preload_test(preload_vulkan --api vulkan)
        uih_add_preload_test(preload_vulkan_device --api vulkan --device-proc-addr)
        uih_add_preload_test(preload_vulkan_transfer_only --api vulkan --transfer-only)
        uih_add_preload_test(preload_glx_resize --api opengl --resize)
        uih_add_preload_test(preload_egl_resize --api opengl --egl --resize)
        uih_add_preload_test(preload_glx_recreate_context --api opengl --recreate-context)
        uih_add_preload_test(preload_egl_recreate_context --api opengl --egl --recreate-context)
        uih_add_preload_test(preload_glx_bound_framebuffer --api opengl --bound-framebuffer)
        uih_add_preload_test(preload_egl_bound_framebuffer --api opengl --egl --bound-framebuffer)
        uih_add_preload_test(preload_egl_swap_with_damage --api opengl --egl --swap-with-damage)
        uih_add_preload_test(preload_vulkan_resize --api vulkan --resize)
        uih_add_preload_test(preload_glx_reload --api opengl --reload)
        uih_add_preload_test(preload_vulkan_reload --api vulkan --reload)
        uih_add_preload_test(preload_glx_second_window --api opengl --second-window)
        uih_add_preload_test(preload_vulkan_second_window --api vulkan --second-window)

        # The hook with the remote control on, driven as remote/uih_mcp.py does.
        add_library(uih_remote_preload SHARED remote_preload.cpp c_api.c)
        target_link_libraries(uih_remote_preload PRIVATE uih)
        # src/internal.h, for the engine call of UIH_TEST_GAME_THREAD.
        target_include_directories(uih_remote_preload PRIVATE ${PROJECT_SOURCE_DIR}/src)
        target_link_options(uih_remote_preload PRIVATE LINKER:--no-undefined)
        string(REPLACE $<TARGET_FILE:uih_example> $<TARGET_FILE:uih_remote_preload> UIH_REMOTE_PRELOAD "${UIH_PRELOAD}")
        function(uih_add_remote_test name)
            uih_add_host_test(${name} ${ARGN} --remote)
            # The tools of UIH_TEST_GAME_THREAD: an engine call from another thread of the game.
            set_tests_properties(${name} PROPERTIES ENVIRONMENT "LD_PRELOAD=${UIH_REMOTE_PRELOAD};UIH_TEST_GAME_THREAD=1;${UIH_SANITIZER_OPTIONS}")
        endfunction()
        uih_add_remote_test(preload_glx_remote --api opengl)
        uih_add_remote_test(preload_egl_remote --api opengl --egl)
        uih_add_remote_test(preload_vulkan_remote --api vulkan)
        # The objects of a Unity game, on the fake runtime.
        uih_add_remote_test(preload_glx_remote_mono --api opengl --engine $<TARGET_FILE:uih_fake_mono>)
        uih_add_remote_test(preload_vulkan_remote_il2cpp --api vulkan --engine $<TARGET_FILE:uih_fake_il2cpp>)
        uih_add_remote_test(preload_glx_remote_unreal5 --api opengl --unreal 5 --dump-sdk ${CMAKE_CURRENT_BINARY_DIR}/sdk5/uih_sdk.hpp)
        uih_add_remote_test(preload_vulkan_remote_unreal4 --api vulkan --unreal 4 --dump-sdk ${CMAKE_CURRENT_BINARY_DIR}/sdk4/uih_sdk.hpp)
        # A library built against the SDK of each, run without the hook.
        uih_add_sdk_test(5 preload_glx_remote_unreal5 opengl)
        uih_add_sdk_test(4 preload_vulkan_remote_unreal4 vulkan)
        # A real Mono runtime, as a Unity player embeds its own, running
        # tests/mono/Game.cs: when the system has Mono and its C# compiler.
        find_program(UIH_MCS mcs)
        find_library(UIH_MONO_RUNTIME NAMES libmonosgen-2.0.so.1)
        if(UIH_MCS AND UIH_MONO_RUNTIME)
            set(UIH_GAME_DLL ${CMAKE_CURRENT_BINARY_DIR}/mono/Game.dll)
            add_custom_command(OUTPUT ${UIH_GAME_DLL}
                               COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/mono
                               COMMAND ${UIH_MCS} -target:library -out:${UIH_GAME_DLL} ${CMAKE_CURRENT_SOURCE_DIR}/mono/Game.cs
                               DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/mono/Game.cs)
            add_custom_target(uih_mono_game ALL DEPENDS ${UIH_GAME_DLL})
            uih_add_remote_test(preload_glx_remote_real_mono --api opengl --mono ${UIH_MONO_RUNTIME} ${UIH_GAME_DLL})
        endif()
        # The same tools, registered through the C interface.
        uih_add_host_test(preload_glx_remote_c_api --api opengl --remote)
        set_tests_properties(preload_glx_remote_c_api PROPERTIES ENVIRONMENT "LD_PRELOAD=${UIH_REMOTE_PRELOAD};UIH_TEST_C_TOOLS=1;${UIH_SANITIZER_OPTIONS}")

        # The hook with a probe of the mouse wheel, for the input scenario.
        add_library(uih_input_preload SHARED input_preload.cpp)
        target_link_libraries(uih_input_preload PRIVATE uih)
        target_link_options(uih_input_preload PRIVATE LINKER:--no-undefined)
        string(REPLACE $<TARGET_FILE:uih_example> $<TARGET_FILE:uih_input_preload> UIH_INPUT_PRELOAD "${UIH_PRELOAD}")
        foreach(api opengl vulkan)
            uih_add_host_test(preload_${api}_input --api ${api} --input x11)
            set_tests_properties(preload_${api}_input PROPERTIES ENVIRONMENT "LD_PRELOAD=${UIH_INPUT_PRELOAD};${UIH_SANITIZER_OPTIONS}")
        endforeach()

        # The Wayland application, in Weston: ctest -L wayland under tests/wayland.sh.
        if(TARGET uih_host_wayland)
            function(uih_add_wayland_test name preload)
                add_test(NAME ${name} COMMAND uih_host_wayland ${ARGN})
                set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 RUN_SERIAL TRUE LABELS wayland
                                     ENVIRONMENT "LD_PRELOAD=${preload};UIH_DEBUG=1;${UIH_SANITIZER_OPTIONS}")
            endfunction()
            foreach(api opengl vulkan)
                uih_add_wayland_test(wayland_${api} "${UIH_PRELOAD}" --api ${api})
                uih_add_wayland_test(wayland_${api}_reload "${UIH_PRELOAD}" --api ${api} --reload)
                uih_add_wayland_test(wayland_${api}_input "${UIH_INPUT_PRELOAD}" --api ${api} --input wayland)
                uih_add_wayland_test(wayland_${api}_remote "${UIH_REMOTE_PRELOAD}" --api ${api} --remote)
            endforeach()
        endif()
        # The hook with a render callback that faults, for the fault scenario.
        add_library(uih_fault_preload SHARED fault_preload.cpp)
        target_link_libraries(uih_fault_preload PRIVATE uih)
        target_link_options(uih_fault_preload PRIVATE LINKER:--no-undefined)
        string(REPLACE $<TARGET_FILE:uih_example> $<TARGET_FILE:uih_fault_preload> UIH_FAULT_PRELOAD "${UIH_PRELOAD}")
        # AddressSanitizer leaves the faults to the handler of the hook.
        set(UIH_FAULT_SANITIZER_OPTIONS)
        if(UIH_SANITIZE)
            set(UIH_FAULT_SANITIZER_OPTIONS "ASAN_OPTIONS=detect_leaks=0:handle_segv=0" "UBSAN_OPTIONS=print_stacktrace=1")
        endif()
        foreach(api opengl vulkan)
            foreach(fault access exception draw)
                uih_add_host_test(preload_${api}_fault_${fault} --api ${api} --fault)
                set_tests_properties(preload_${api}_fault_${fault} PROPERTIES
                                     ENVIRONMENT "LD_PRELOAD=${UIH_FAULT_PRELOAD};UIH_TEST_FAULT=${fault};${UIH_FAULT_SANITIZER_OPTIONS}")
            endforeach()
        endforeach()
        # The Vulkan loader opened as libvulkan.so, the name the development package installs.
        find_library(UIH_VULKAN_LOADER NAMES libvulkan.so.1)
        if(UIH_VULKAN_LOADER)
            set(unversioned ${CMAKE_CURRENT_BINARY_DIR}/unversioned/libvulkan.so)
            file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/unversioned)
            file(CREATE_LINK ${UIH_VULKAN_LOADER} ${unversioned} SYMBOLIC)
            uih_add_preload_test(preload_vulkan_unversioned --api vulkan --vulkan-library ${unversioned})
        endif()
    endif()
endif()
