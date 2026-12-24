set_project("BurnMail")
set_version("0.1.0")
set_xmakever("2.9.0")

set_languages("c11", "cxx20")
set_warnings("all")

add_rules("mode.debug", "mode.release")
add_rules("plugin.compile_commands.autoupdate", {outputdir = ".vscode"})

-- Toolchain & platform baseline
if is_plat("windows") then
    set_toolchains("clang-cl")
    set_config("vs_toolset", "14.44")
    add_defines(
        "WIN32_LEAN_AND_MEAN",
        "NOMINMAX",
        "_WIN32_WINNT=0x0601",
        "WINVER=0x0601",
        "NTDDI_VERSION=0x06010000"
    )
    add_cxflags("/utf-8", {tools = {"cl", "clang_cl"}})
elseif not is_plat("android", "iphoneos") then
    set_toolchains("clang")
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

-- Core dependencies
add_requires("openssl3")
add_requires("libcurl", {configs = {openssl3 = true}})
add_requires("sqlite3")
add_requires("nlohmann_json")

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

    add_packages("libcurl", "openssl3", "sqlite3", "nlohmann_json")

    if is_plat("windows") then
        if has_config("shared_core") then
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
    end
target_end()

if has_config("build_tests") then
    target("burnmail_tests")
        set_kind("binary")
        add_deps("burnmail_core")
        add_files("tests/**.cpp")
        if is_plat("windows") then
            local manifest = path.join(os.projectdir(), "res/windows/burnmail.manifest")
            add_ldflags(
                "/SUBSYSTEM:CONSOLE,6.01",
                "/MANIFEST:EMBED",
                "/MANIFESTINPUT:" .. manifest,
                {force = true}
            )
        end
    target_end()
end
