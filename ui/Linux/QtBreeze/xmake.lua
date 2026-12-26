-- Linux Qt 6 (KDE Breeze) — 100% native xmake build (ZERO CMake!)
-- On Linux (or Windows with MSVC Qt kit): uses xmake's built-in `qt.widgetapp` rule directly.
-- On Windows with Qt MinGW kit (e.g. D:\Qt\6.10.0\mingw_64) inside an MSVC/clang-cl workspace:
-- uses a per-target `qt_mingw` standalone toolchain + native xmake moc rule, linking burnmail_core.dll via C11 ABI.

local win_qt_mingw_dir = nil
local win_mingw_sdk    = nil
if is_plat("windows") then
    local msvc_kits = os.dirs("D:/Qt/6.*/msvc*_64")
    if #msvc_kits == 0 then
        local env_qt = os.getenv("QT6_DIR")
        if env_qt and os.isfile(path.join(env_qt, "bin", "moc.exe")) and env_qt:find("mingw", 1, true) then
            win_qt_mingw_dir = env_qt
        else
            local kits = os.dirs("D:/Qt/6.*/mingw_64")
            table.sort(kits)
            win_qt_mingw_dir = kits[#kits]
        end
        local mingw_dirs = os.dirs("D:/Qt/Tools/mingw*_64")
        table.sort(mingw_dirs)
        win_mingw_sdk = mingw_dirs[#mingw_dirs]
    end
end

if win_qt_mingw_dir and win_mingw_sdk then
    toolchain("qt_mingw")
        set_kind("standalone")
        set_sdkdir(win_mingw_sdk)
        set_bindir(path.join(win_mingw_sdk, "bin"))
        set_toolset("cc",  "gcc")
        set_toolset("cxx", "g++")
        set_toolset("ld",  "g++")
        set_toolset("sh",  "g++")
        set_toolset("ar",  "ar")
    toolchain_end()

    rule("qt_mingw_moc")
        set_extensions(".h")
        on_build_file(function (target, sourcefile, opt)
            import("core.project.depend")
            import("utils.progress")
            local moc_exe = path.join(win_qt_mingw_dir, "bin", "moc.exe")
            local outdir  = path.join(target:autogendir(), "moc")
            local moc_cpp = path.join(outdir, "moc_" .. path.basename(sourcefile) .. ".cpp")
            local objfile = target:objectfile(moc_cpp)
            table.insert(target:objectfiles(), objfile)

            depend.on_changed(function ()
                os.mkdir(outdir)
                progress.show(opt.progress, "${color.build.object}moc.qt6 %s", sourcefile)
                os.vrunv(moc_exe, {
                    sourcefile,
                    "-o", moc_cpp,
                    "-I" .. path.join(win_qt_mingw_dir, "include"),
                    "-I" .. path.join(win_qt_mingw_dir, "include", "QtCore"),
                    "-I" .. path.join(win_qt_mingw_dir, "include", "QtGui"),
                    "-I" .. path.join(win_qt_mingw_dir, "include", "QtWidgets"),
                    "-I" .. path.join(win_qt_mingw_dir, "include", "QtSvg"),
                    "-I" .. path.join(os.projectdir(), "include")
                })
                local compinst = target:compiler("cxx")
                local compflags = compinst:compflags({target = target})
                os.mkdir(path.directory(objfile))
                os.vrunv(compinst:program(), table.join(compflags, {"-c", "-o", objfile, moc_cpp}))
            end, {files = {sourcefile}})
        end)
    rule_end()
end

target("ui_linux_qtbreeze")
    set_basename("BurnMail.Breeze")
    set_default(false)

    add_includedirs(".", "$(projectdir)/include")
    add_files(
        "main.cpp",
        "CredentialStore.cpp",
        "QtMathPngRenderer.cpp",
        "QtHtmlWidget.cpp",
        "BreezeWindow.cpp"
    )

    if win_qt_mingw_dir and win_mingw_sdk then
        set_kind("binary")
        set_toolchains("qt_mingw")
        set_languages("cxx20")
        add_deps("burnmail_core", {inherit = false})
        add_files("QtHtmlWidget.h", "BreezeWindow.h", {rules = "qt_mingw_moc"})

        local qt_inc = path.join(win_qt_mingw_dir, "include")
        add_includedirs(
            qt_inc,
            path.join(qt_inc, "QtCore"),
            path.join(qt_inc, "QtGui"),
            path.join(qt_inc, "QtWidgets"),
            path.join(qt_inc, "QtSvg")
        )
        add_linkdirs(path.join(win_qt_mingw_dir, "lib"))
        add_links("Qt6Widgets", "Qt6Svg", "Qt6Gui", "Qt6Core", "advapi32", "shell32")
        add_cxflags("-O2", "-Wall", {force = true})
        add_ldflags("-mwindows", {force = true})

        after_load(function (target)
            local core = target:dep("burnmail_core")
            if core then
                target:add("ldflags", path.absolute(core:targetfile()), {force = true})
            end
        end)

        before_link(function (target)
            local windres = path.join(win_mingw_sdk, "bin", "windres.exe")
            local rc_file = path.join(os.projectdir(), "res/windows/icons/burnmail-breeze.rc")
            if os.isfile(windres) and os.isfile(rc_file) then
                local res_obj = path.join(target:autogendir(), "burnmail_breeze_rc.o")
                os.mkdir(path.directory(res_obj))
                os.vrunv(windres, {"-I", path.directory(rc_file), "-i", rc_file, "-O", "coff", "-o", res_obj})
                table.insert(target:objectfiles(), res_obj)
            end
        end)

        on_run(function (target)
            local envs = os.getenvs()
            envs.PATH = path.join(win_mingw_sdk, "bin") .. ";" .. path.join(win_qt_mingw_dir, "bin") .. ";" .. (envs.PATH or "")
            envs.QT_PLUGIN_PATH = path.join(win_qt_mingw_dir, "plugins")
            os.execv(target:targetfile(), {}, {envs = envs, curdir = path.directory(target:targetfile())})
        end)
    else
        -- Native xmake Qt 6 widgetapp rule (Linux KDE / Windows MSVC Qt kit)
        add_rules("qt.widgetapp")
        add_deps("burnmail_core")
        add_frameworks("QtWidgets", "QtSvg")
        if is_plat("linux") then
            add_frameworks("QtDBus")
        end
        add_files("QtHtmlWidget.h", "BreezeWindow.h")
        if is_plat("windows") then
            add_syslinks("advapi32", "shell32")
        end
    end
target_end()
