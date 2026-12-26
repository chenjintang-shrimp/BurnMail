if is_plat("windows") then
    target("ui_windows_metro")
        set_kind("binary")
        set_basename("BurnMail.Metro")
        set_default(false)

        add_deps("burnmail_core")
        add_includedirs(".")
        add_files("*.cpp", "../../../res/windows/icons/burnmail-metro.rc")

        add_defines("UNICODE", "_UNICODE")
        add_syslinks(
            "user32",
            "gdi32",
            "advapi32",
            "shell32",
            "ole32",
            "uuid",
            "dwmapi",
            "d2d1",
            "dwrite",
            "windowscodecs",
            "uxtheme"
        )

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
