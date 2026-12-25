-- Linux GNOME (GTK 4 + libadwaita) — 100% native xmake target!
-- Uses pkgconfig::gtk4 and pkgconfig::libadwaita-1 on Linux (Arch/Fedora/Ubuntu/etc.).

if is_plat("linux") then
    add_requires("pkgconfig::gtk4", {optional = true})
    add_requires("pkgconfig::libadwaita-1", {optional = true})

    target("ui_linux_gnome")
        set_kind("binary")
        set_basename("BurnMail.Gnome")
        set_default(false)

        add_deps("burnmail_core")
        add_packages("pkgconfig::gtk4", "pkgconfig::libadwaita-1")
        add_includedirs(".", "$(projectdir)/include")

        add_files(
            "main.cpp",
            "CredentialStore.cpp",
            "MathPngRenderer.cpp",
            "GtkHtmlCanvas.cpp",
            "GnomeWindow.cpp"
        )

        add_cxflags("-Wall", "-Wextra", {tools = {"clang", "gcc"}})
        add_rpathdirs("$ORIGIN")
    target_end()
end
