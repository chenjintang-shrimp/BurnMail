-- BurnMail Smart Linux Native Launcher (`BurnMail`)
-- Auto-detects desktop environment (GNOME / KDE), supports `--ui <auto|gnome|kde|cmp>`,
-- persists choice in `~/.config/burnmail/launcher.conf`, and handles clean handoff via `--wait-pid`.

if is_plat("linux") then
    target("burnmail")
        set_kind("binary")
        set_basename("BurnMail")
        set_default(false)

        add_files("main.cpp")
        add_includedirs("../Common")
        add_languages("cxx20")
        add_cxflags("-Wall", "-Wextra", {tools = {"clang", "gcc"}})
    target_end()
end
