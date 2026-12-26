set_project("BurnMail")
set_version("0.1.0")
set_xmakever("2.9.0")

set_languages("c11", "cxx20")
set_warnings("all")

add_rules("mode.debug", "mode.release")
add_rules("plugin.compile_commands.autoupdate", {outputdir = ".vscode"})

option("win_msvcrt")
    set_default(false)
    set_showmenu(true)
    set_description("Build Windows 7-8.1 targets (core, launcher, aero, metro) against msvcrt.dll via MinGW-w64 (no UCRT)")
option_end()

option("linux_glibc_ver")
    set_default("")
    set_showmenu(true)
    set_description("Target a lower glibc symbol version on Linux via zig cc/c++ (e.g. 2.28 or 2.17)")
option_end()

local function find_mingw_msvcrt_dir()
    if os.isfile("D:/msys64/mingw64/bin/g++.exe") then
        return "D:/msys64/mingw64"
    end
    local qt_mingws = os.dirs("D:/Qt/Tools/mingw*_64")
    table.sort(qt_mingws)
    if #qt_mingws > 0 and os.isfile(path.join(qt_mingws[#qt_mingws], "bin/g++.exe")) then
        return qt_mingws[#qt_mingws]
    end
    return nil
end

if is_plat("windows") and has_config("win_msvcrt") then
    local mdir = find_mingw_msvcrt_dir()
    if mdir then
        toolchain("mingw_msvcrt")
            set_kind("standalone")
            set_sdkdir(mdir)
            set_bindir(path.join(mdir, "bin"))
            set_toolset("cc",  "gcc")
            set_toolset("cxx", "g++")
            set_toolset("ld",  "g++")
            set_toolset("sh",  "g++")
            set_toolset("ar",  "ar")
        toolchain_end()
    end
end

-- Toolchain & platform baseline
if is_plat("windows") then
    if has_config("win_msvcrt") then
        set_toolchains("mingw_msvcrt")
        add_defines(
            "WIN32_LEAN_AND_MEAN",
            "NOMINMAX",
            "_CRT_SECURE_NO_WARNINGS",
            "_WIN32_WINNT=0x0601",
            "WINVER=0x0601",
            "NTDDI_VERSION=0x06010000"
        )
    else
        set_toolchains("clang-cl", {vs_toolset = "14.44"})
        set_config("vs_toolset", "14.44")
        add_defines(
            "WIN32_LEAN_AND_MEAN",
            "NOMINMAX",
            "_CRT_SECURE_NO_WARNINGS",
            "_WIN32_WINNT=0x0601",
            "WINVER=0x0601",
            "NTDDI_VERSION=0x06010000"
        )
        add_cxflags("/utf-8", {tools = {"cl", "clang_cl"}})
    end
elseif is_plat("linux") then
    local glibc_ver = get_config("linux_glibc_ver")
    if has_config("linux_musl") then
        set_toolchains("zig_musl")
    elseif glibc_ver and #glibc_ver > 0 then
        set_toolchains("zig_glibc")
    else
        set_toolchains("clang")
    end
elseif not is_plat("android", "iphoneos") then
    set_toolchains("clang")
end

option("linux_musl")
    set_default(false)
    set_showmenu(true)
    set_description("Build Linux core/CLI targets against musl libc via zig cc/c++ (x86_64-linux-musl)")
option_end()

option("linux_system_deps")
    set_default(true)
    set_showmenu(true)
    set_description("Use Linux distro system packages (pkg-config/pacman) for burnmail_core when not using musl")
option_end()

if is_plat("linux") then
    toolchain("zig_musl")
        set_kind("standalone")
        set_toolset("cc", "zig cc")
        set_toolset("cxx", "zig c++")
        set_toolset("ld", "zig c++")
        set_toolset("sh", "zig c++")
        set_toolset("ar", "zig ar")
        add_cxflags("-target", "x86_64-linux-musl", {force = true})
        add_ldflags("-target", "x86_64-linux-musl", {force = true})
        add_shflags("-target", "x86_64-linux-musl", {force = true})
    toolchain_end()

    toolchain("zig_glibc")
        set_kind("standalone")
        set_toolset("cc", "zig cc")
        set_toolset("cxx", "zig c++")
        set_toolset("ld", "zig c++")
        set_toolset("sh", "zig c++")
        set_toolset("ar", "zig ar")
        on_load(function (tc)
            local gv = get_config("linux_glibc_ver") or "2.28"
            local tgt = "x86_64-linux-gnu." .. gv
            tc:add("cxflags", "-target", tgt, {force = true})
            tc:add("ldflags", "-target", tgt, {force = true})
            tc:add("shflags", "-target", tgt, {force = true})
        end)
    toolchain_end()
end

option("shared_core")
    set_default(true)
    set_showmenu(true)
    set_description("Build burnmail_core as a shared library (recommended for C ABI consumers)")
option_end()

option("build_tests")
    set_default(false)
    set_showmenu(true)
    set_description("Build BurnMail core tests")
option_end()

option("build_tui")
    set_default(true)
    set_showmenu(true)
    set_description("Build BurnMail interactive TUI client")
option_end()

-- Override litehtml package to pull upstream master with clang-tidy linting disabled
package("litehtml")
    set_homepage("http://www.litehtml.com/")
    set_description("Fast and lightweight HTML/CSS rendering engine (upstream master)")
    set_license("BSD-3-Clause")

    add_urls("https://github.com/litehtml/litehtml.git")
    add_deps("cmake", "gumbo-parser")

    on_install(function (package)
        local configs = {
            "-DBUILD_TESTING=OFF",
            "-DLITEHTML_BUILD_TESTING=OFF",
            "-DLITEHTML_ENABLE_LINT=OFF",
            "-DEXTERNAL_GUMBO=ON"
        }
        table.insert(configs, "-DCMAKE_BUILD_TYPE=" .. (package:is_debug() and "Debug" or "Release"))
        table.insert(configs, "-DBUILD_SHARED_LIBS=" .. (package:config("shared") and "ON" or "OFF"))
        if package:is_plat("windows") and package:config("shared") then
            table.insert(configs, "-DCMAKE_WINDOWS_EXPORT_ALL_SYMBOLS=ON")
        end
        import("package.tools.cmake").install(package, configs, {packagedeps = "gumbo-parser"})
        os.cp("include/litehtml.h", package:installdir("include"))
    end)
package_end()

-- Core dependencies
local use_linux_sys = is_plat("linux") and has_config("linux_system_deps") and not has_config("linux_musl") and (not get_config("linux_glibc_ver") or #get_config("linux_glibc_ver") == 0)
if use_linux_sys then
    add_requires(
        "pkgconfig::openssl",
        "pkgconfig::libcurl",
        "pkgconfig::sqlite3",
        "pkgconfig::nlohmann_json",
        "pkgconfig::md4c",
        "pkgconfig::md4c-html"
    )
else
    add_requires("openssl3")
    add_requires("libcurl", {configs = {openssl3 = true}})
    add_requires("sqlite3")
    add_requires("nlohmann_json")
    add_requires("litehtml master")
    add_requires("md4c")
end

target("burnmail_core")
    if has_config("shared_core") then
        set_kind("shared")
    else
        set_kind("static")
        add_defines("BURNMAIL_STATIC", {public = true})
    end

    add_defines("BURNMAIL_BUILDING_CORE")

    add_includedirs("include", {public = true})
    add_includedirs("src", {private = true})

    add_headerfiles("include/(burnmail/**.h)")
    add_files("src/**.cpp")

    if use_linux_sys then
        add_packages(
            "pkgconfig::openssl",
            "pkgconfig::libcurl",
            "pkgconfig::sqlite3",
            "pkgconfig::nlohmann_json",
            "pkgconfig::md4c",
            "pkgconfig::md4c-html"
        )
        add_includedirs("/usr/include/litehtml")
        add_syslinks("litehtml", "pthread", "dl")
    else
        add_packages("libcurl", "openssl3", "sqlite3", "nlohmann_json", "litehtml", "md4c")
    end

    if is_plat("windows") then
        add_syslinks("winhttp", "ws2_32", "crypt32")
        if has_config("shared_core") and not has_config("win_msvcrt") then
            local manifest = path.join(os.projectdir(), "res/windows/burnmail.manifest")
            add_shflags(
                "/SUBSYSTEM:WINDOWS,6.01",
                "/MANIFEST:EMBED",
                "/MANIFESTINPUT:" .. manifest,
                {force = true}
            )
        end
    else
        add_cxflags("-fvisibility=hidden", {tools = {"gcc", "clang"}})
        if is_plat("macosx", "iphoneos") then
            add_frameworks("CoreFoundation", "CFNetwork")
        end
    end
target_end()

if has_config("build_tests") then
    target("burnmail_tests")
        set_kind("binary")
        add_deps("burnmail_core")
        add_files("tests/**.cpp")
        if is_plat("windows") then
            add_syslinks("ws2_32")
            local manifest = path.join(os.projectdir(), "res/windows/burnmail.manifest")
            add_ldflags(
                "/SUBSYSTEM:CONSOLE,6.01",
                "/MANIFEST:EMBED",
                "/MANIFESTINPUT:" .. manifest,
                {force = true}
            )
        elseif is_plat("linux") then
            add_rpathdirs("$ORIGIN")
        end
    target_end()
end

if has_config("build_tui") then
    target("burnmail_tui")
        set_kind("binary")
        add_deps("burnmail_core")
        add_files("tools/tui/**.cpp")
        if is_plat("windows") then
            local manifest = path.join(os.projectdir(), "res/windows/burnmail.manifest")
            add_ldflags(
                "/SUBSYSTEM:CONSOLE,6.01",
                "/MANIFEST:EMBED",
                "/MANIFESTINPUT:" .. manifest,
                {force = true}
            )
        elseif is_plat("linux") then
            add_rpathdirs("$ORIGIN")
        end
    target_end()
end

option("build_qt")
    set_default(false)
    set_showmenu(true)
    set_description("Enable Qt 6 Breeze UI target on macOS (always enabled on Linux/Windows)")
option_end()

-- Sub-workspace native UI projects
if is_plat("windows") then
    includes("ui/Windows/Launcher/xmake.lua")
    includes("ui/Windows/Aero/xmake.lua")
    includes("ui/Windows/Metro/xmake.lua")
    if not has_config("win_msvcrt") then
        includes("ui/Windows/Fluent1/xmake.lua")
        includes("ui/Windows/Fluent2/xmake.lua")
    end
end
if (is_plat("linux", "windows") or (is_plat("macosx") and has_config("build_qt"))) and not has_config("win_msvcrt") then
    includes("ui/Linux/QtBreeze/xmake.lua")
end
if is_plat("linux") then
    includes("ui/Linux/Launcher/xmake.lua")
    includes("ui/Linux/GnomeAdwaita/xmake.lua")
end
if not has_config("win_msvcrt") then
    includes("ui/ComposeMultiplatform/xmake.lua")
end

-- Release packaging (xpack)
includes("@builtin/xpack")
includes("xpack.lua")

target("make_ide_happy")
    set_kind("object")
    add_includedirs("include")
    add_headerfiles("include/(burnmail/**.h)")
    add_files("nothing.cpp")

    on_load(function (target)
        local root = os.projectdir()
        local include_dir = path.join(root, "include")
        local out_file = path.join(root, "nothing.cpp")

        local headers = os.files(path.join(include_dir, "burnmail/**.h"))
        table.sort(headers)

        local lines = {
            "// Auto-generated by xmake target `make_ide_happy`. Do not edit manually.",
            "// Includes all exported BurnMail C ABI headers for IDE indexing and header checks.",
            ""
        }
        for _, header in ipairs(headers) do
            local rel = path.relative(header, include_dir):gsub("\\", "/")
            table.insert(lines, string.format('#include "%s"', rel))
        end

        local content = table.concat(lines, "\n") .. "\n"
        local existing = os.isfile(out_file) and io.readfile(out_file) or nil
        if existing ~= content then
            io.writefile(out_file, content)
        end
    end)
target_end()
