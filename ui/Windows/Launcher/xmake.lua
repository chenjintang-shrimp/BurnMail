-- BurnMail Smart Windows Era Launcher (BurnMail.exe)
-- Auto-detects Windows Vista/7 (Aero), 8/8.1 (Metro), 10 (Fluent 1.0), 11+ (Fluent 2.0),
-- supports `--ui <auto|aero|metro|fluent1|fluent2|qt|cmp>` with persistent Registry memory and smooth handoff.

if is_plat("windows") then
    target("burnmail")
        set_kind("binary")
        set_basename("BurnMail")
        set_default(false)

        add_files("main.cpp", "../../../res/windows/icons/burnmail-launcher.rc")
        add_includedirs("../Common")

        add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX", "UNICODE", "_UNICODE")
        add_syslinks("user32", "advapi32", "shell32")

        if has_config("win_msvcrt") then
            add_ldflags("-mwindows", "-municode", {force = true})
        else
            local manifest = path.join(os.projectdir(), "res/windows/burnmail.manifest")
            add_ldflags(
                "/SUBSYSTEM:WINDOWS,6.01",
                "/ENTRY:wWinMainCRTStartup",
                "/MANIFEST:EMBED",
                "/MANIFESTINPUT:" .. manifest,
                {force = true}
            )
        end
    target_end()
end
