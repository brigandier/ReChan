newoption { trigger = "tests", description = "Build resource and controller tests without game data" }

workspace "rechan"
    architecture "x86_64"
    configurations { "Debug", "Release", "ReleaseASan", "Shipping", "Headless", "HeadlessASan" }
    location "build"
    startproject "rechan"

    filter "system:windows"
        toolset (_ACTION == "vs2022" and "v143" or "v145")
        -- Parallel translation units race on the shared compiler PDB (C1041).
        buildoptions { "/FS" }
    filter {}

if _OPTIONS["tests"] then
    project "support-tests"
        kind "ConsoleApp"
        language "C++"
        cppdialect "C++20"
        staticruntime "on"
        runtime "Release"
        targetdir "build/tests"
        objdir "build/obj/tests/%{cfg.buildcfg}/support"
        includedirs { "src", "vendor/libp3d" }
        files { "tests/subtitles.cpp", "tests/promptstyle.cpp", "tests/controllerfeedback.cpp", "tests/controllerspeaker.cpp", "src/radmovie/subtitles.cpp" }
        filter { "system:windows", "configurations:ReleaseASan" }
            targetname "support-tests-asan"
            buildoptions { "/fsanitize=address" }
        filter {}

    project "gamepad-tests"
        kind "ConsoleApp"
        language "C++"
        cppdialect "C++20"
        staticruntime "on"
        runtime "Release"
        targetdir "build/tests"
        objdir "build/obj/tests/%{cfg.buildcfg}/gamepad"
        includedirs { "vendor/libp3d", "vendor/libp3d/vendor/sdl2/include" }
        defines { "SDL_MAIN_HANDLED", "SDL_STATIC" }
        files { "tests/gamepad.cpp" }
        links { "libp3d" }
        filter "system:windows"
            links { "opengl32", "cfgmgr32", "imm32", "setupapi", "version", "winmm" }
        filter "system:linux"
            links { "GL", "X11", "Xcursor", "Xi", "Xinerama", "Xrandr", "SDL2", "pthread", "dl", "m" }
        filter {}
end

outputdir = "%{cfg.buildcfg}-%{cfg.system}-%{cfg.architecture}"

include "vendor/libp3d"

-- rechan
project "rechan"
    kind "ConsoleApp"
    language "C++"
    local buildCommit = os.outputof("git rev-parse --short=12 HEAD"):gsub("%s+", "")
    if buildCommit:match("^[0-9a-f]+$") then
        if os.outputof("git status --porcelain --untracked-files=no"):match("%S") then buildCommit = buildCommit .. "-dirty" end
        defines { 'RECHAN_BUILD_COMMIT="' .. buildCommit .. '"' }
    end
    cppdialect "C++20"
    staticruntime "on"
    targetdir "bin"
    objdir    ("%{wks.location}/obj/" .. outputdir .. "/%{prj.name}")
    debugdir  "bin"
    multiprocessorcompile "on"

    files {
        "src/**.h",
        "src/**.cpp",
        "vendor/cgltf/cgltf.h",
    }

    if _OPTIONS["tests"] then
        defines { "RECHAN_VISUAL_TESTS" }
        includedirs { "vendor/libp3d/vendor/glad/include" }
        files { "tests/movievisual.cpp", "tests/printegration.cpp", "tests/runtime.cpp", "tests/speakerprobe.cpp", "tests/rendering.cpp" }
    end

    filter "system:windows"
        files { "src/pc/rechan.rc" }
    filter {}

    includedirs {
        "src",
        "vendor/libp3d",
        "vendor/libp3d/vendor/imgui",
        "vendor/miniaudio",
        "vendor/cgltf",
    }

    links {
        "libp3d",
    }
	defines { "_CRT_SECURE_NO_WARNINGS" }

    filter "system:windows"
        systemversion "latest"
        defines { "RC_PLATFORM_WINDOWS" }
        links {
            "opengl32",
            "dbghelp",
            "cfgmgr32",
            "imm32",
            "setupapi",
            "version",
            "winmm",
            "ole32", "uuid",
        }

    filter "system:linux"
        defines { "RC_PLATFORM_LINUX", "PLATFORM_LINUX" }
        linkoptions { "-rdynamic" }
        links {
            "GL", "X11", "Xcursor", "Xi", "Xinerama", "Xrandr",
            "SDL2", "pthread", "dl", "m",
        }

    filter "configurations:Headless"
        defines { "NDEBUG", "RC_PLATFORM_NULL" }
        runtime "Release"
        optimize "on"
        symbols "on"
        targetname "rechan-headless"

    filter { "system:linux", "configurations:Headless" }
        removelinks { "GL", "X11", "Xcursor", "Xi", "Xinerama", "Xrandr", "SDL2" }

    filter { "system:windows", "configurations:Headless" }
        removelinks { "opengl32" }

    -- HeadlessASan: null platform plus AddressSanitizer, for unattended stability runs.
    filter "configurations:HeadlessASan"
        defines { "NDEBUG", "RC_PLATFORM_NULL", "_DISABLE_STL_ANNOTATION" }
        runtime "Release"
        optimize "on"
        symbols "on"
        targetname "rechan-headless-asan"

    filter { "system:windows", "configurations:HeadlessASan" }
        removelinks { "opengl32" }
        editandcontinue "off"
        buildoptions { "/fsanitize=address" }

    -- Every config shares targetdir "bin" so the game finds its assets, so each
    -- needs its own targetname or they silently overwrite each other's exe.
    -- Release and Shipping deliberately both stay "rechan": pack-win64.ps1
    -- packages bin/rechan.exe by name.
    filter "configurations:Debug"
        runtime "Debug"
        symbols "on"
        defines { "DEBUG" }
        targetname "rechan-debug"

    filter "configurations:Release*"
        defines { "NDEBUG" }
        runtime "Release"
        optimize "on"

    filter { "system:windows", "configurations:Release" }
        symbols "on"
        kind "WindowedApp"
        entrypoint "mainCRTStartup"

    -- ReleaseASan: optimized (keeps the layout-sensitive bug live) + AddressSanitizer.
    -- Kept as ConsoleApp so ASan diagnostics print to a console window.
    filter "configurations:ReleaseASan"
        symbols "on"
        targetname "rechan-asan"

    filter { "system:windows", "configurations:ReleaseASan" }
        editandcontinue "off"
        buildoptions { "/fsanitize=address" }
        -- libp3d is linked without ASan; disable STL container annotations so the
        -- instrumented rechan objects match (avoids LNK2038 annotate_* mismatches).
        defines { "_DISABLE_STL_ANNOTATION" }

    filter { "system:linux", "configurations:ReleaseASan" }
        buildoptions { "-fsanitize=address" }
        linkoptions { "-fsanitize=address" }

    filter "configurations:Shipping"
        defines { "NDEBUG" }
        runtime "Release"
        optimize "on"

    filter { "system:windows", "configurations:Shipping" }
        kind "WindowedApp"
        entrypoint "mainCRTStartup"
        postbuildcommands {
            'powershell -ExecutionPolicy Bypass -File "$(ProjectDir)../scripts/pack-win64.ps1" -Root "$(ProjectDir).."'
        }

    filter { "system:linux", "configurations:Shipping" }
        postbuildcommands {
            'bash ../scripts/pack-linux64.sh ..'
        }

    filter {}
