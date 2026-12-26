-- BurnMail Release Packaging (`xmake pack`)
-- Bundles:
--   1. burnmail-win10plus : Windows 10/11 full suite (Launcher + Aero / Metro / Fluent1 / Fluent2 / Qt / CMP)
--   2. burnmail-win7-81   : Windows 7 SP1–8.1 legacy suite (Launcher + Aero / Metro, STRICT msvcrt.dll, NO UCRT!)
--   3. burnmail-linux     : Linux suite (Launcher script + GNOME / KDE / CMP, built with lowest feasible glibc)
--   4. burnmail-android   : Android CMP APK bundle

-- Note: helper functions accept `os_mod` from inside `on_package` (xmake script domain),
-- because top-level `os` in description domain is read-only and lacks `os.mkdir`/`os.cp`/`os.rm`.

local function make_helpers(os_mod, path_mod, is_win_host)
    local h = {}

    function h.find_mingw_msvcrt_dir()
        if os_mod.isfile("D:/msys64/mingw64/bin/objdump.exe") then
            return "D:/msys64/mingw64"
        end
        local qt_mingws = os_mod.dirs("D:/Qt/Tools/mingw*_64")
        table.sort(qt_mingws)
        if #qt_mingws > 0 and os_mod.isfile(path_mod.join(qt_mingws[#qt_mingws], "bin/objdump.exe")) then
            return qt_mingws[#qt_mingws]
        end
        return nil
    end

    function h.find_qt_mingw_dir()
        local env_qt = os_mod.getenv("QT6_DIR")
        if env_qt and os_mod.isfile(path_mod.join(env_qt, "bin", "windeployqt.exe")) then
            return env_qt
        end
        local kits = os_mod.dirs("D:/Qt/6.*/mingw_64")
        table.sort(kits)
        return kits[#kits]
    end

    function h.copy_if_exists(src, dst)
        if os_mod.isfile(src) then
            os_mod.mkdir(path_mod.directory(dst))
            os_mod.cp(src, dst)
            return true
        end
        return false
    end

    function h.copy_dir_contents(src_dir, dst_dir)
        if not os_mod.isdir(src_dir) then
            return false
        end
        os_mod.mkdir(dst_dir)
        os_mod.cp(path_mod.join(src_dir, "*"), dst_dir)
        return true
    end

    function h.copy_mingw_runtime_dlls(dst_dir, mdir)
        local bin_dir = path_mod.join(mdir, "bin")
        local dlls = {
            "libgcc_s_seh-1.dll",
            "libstdc++-6.dll",
            "libwinpthread-1.dll",
            "zlib1.dll"
        }
        for _, name in ipairs(dlls) do
            h.copy_if_exists(path_mod.join(bin_dir, name), path_mod.join(dst_dir, name))
        end
    end

    function h.assert_no_ucrt(exe_path, objdump_exe)
        local out = os_mod.iorunv(objdump_exe, {"-p", exe_path}) or ""
        local bad = {}
        local has_msvcrt = false
        for line in out:gmatch("[^\r\n]+") do
            local dll = line:match("DLL Name:%s*(%S+)")
            if dll then
                local low = dll:lower()
                if low == "msvcrt.dll" then
                    has_msvcrt = true
                elseif low:find("ucrtbase", 1, true) or low:find("api-ms-win-crt-", 1, true) or low:find("vcruntime", 1, true) then
                    table.insert(bad, dll)
                end
            end
        end
        assert(#bad == 0, string.format(
            "[win7-81] %s links forbidden UCRT/VC runtime DLLs: %s (must use msvcrt.dll!)",
            path_mod.filename(exe_path), table.concat(bad, ", ")
        ))
        print("[win7-81] CRT OK: %s (msvcrt=%s, UCRT=none)", path_mod.filename(exe_path), tostring(has_msvcrt))
    end

    function h.archive_dir_zip(stage_dir, out_zip)
        os_mod.mkdir(path_mod.directory(out_zip))
        if os_mod.isfile(out_zip) then
            os_mod.rm(out_zip)
        end
        if is_win_host then
            -- Use System.IO.Compression via pwsh (fast, reliable, handles large nested trees)
            local ps = string.format(
                "Add-Type -AssemblyName System.IO.Compression.FileSystem; [System.IO.Compression.ZipFile]::CreateFromDirectory('%s', '%s', [System.IO.Compression.CompressionLevel]::Optimal, $false)",
                stage_dir:gsub("'", "''"), out_zip:gsub("'", "''")
            )
            os_mod.vrunv("pwsh", {"-NoProfile", "-Command", ps})
        else
            os_mod.vrunv("zip", {"-r", "-q", out_zip, "."}, {curdir = stage_dir})
        end
    end

    function h.archive_dir_targz(stage_dir, out_tgz)
        os_mod.mkdir(path_mod.directory(out_tgz))
        if os_mod.isfile(out_tgz) then
            os_mod.rm(out_tgz)
        end
        os_mod.vrunv("tar", {"-czf", out_tgz, "-C", stage_dir, "."})
    end

    return h
end

-- ============================================================================
-- 1. Windows 10+ Full Suite (Launcher + Aero / Metro / Fluent1 / Fluent2 / Qt / CMP)
-- ============================================================================
if is_plat("windows") then
    xpack("burnmail-win10plus")
        set_title("BurnMail for Windows 10+")
        set_description("Full multi-era suite: Smart Launcher + Aero / Metro / Fluent 1.0 / Fluent 2.0 / Qt Breeze / Compose Multiplatform")
        set_author("BurnMail")
        set_company("LinCube")
        set_basename("BurnMail-win10plus-x64-v$(version)")
        set_formats("zip")
        add_targets("burnmail", "burnmail_core", "ui_windows_aero", "ui_windows_metro")

        on_package(function (package)
            local h         = make_helpers(os, path, is_host("windows"))
            local root      = os.projectdir()
            local build_dir = path.join(root, "build/windows/x64/release")
            local stage_dir = path.join(root, "build/xpack/stage/burnmail-win10plus")
            local out_zip   = path.join(package:outputdir(), package:basename() .. ".zip")

            os.rm(stage_dir)
            os.mkdir(stage_dir)

            -- Root launcher & docs
            assert(h.copy_if_exists(path.join(build_dir, "BurnMail.exe"), path.join(stage_dir, "BurnMail.exe")),
                "Missing BurnMail.exe! Run: xmake b burnmail")
            h.copy_if_exists(path.join(root, "README.md"), path.join(stage_dir, "README.md"))
            h.copy_if_exists(path.join(build_dir, "burnmail_core.dll"), path.join(stage_dir, "burnmail_core.dll"))

            -- Aero
            local aero_dir = path.join(stage_dir, "aero")
            assert(h.copy_if_exists(path.join(build_dir, "BurnMail.Aero.exe"), path.join(aero_dir, "BurnMail.Aero.exe")),
                "Missing BurnMail.Aero.exe! Run: xmake b ui_windows_aero")
            h.copy_if_exists(path.join(build_dir, "burnmail_core.dll"), path.join(aero_dir, "burnmail_core.dll"))

            -- Metro (with Windows Phone / W10M responsive mode)
            local metro_dir = path.join(stage_dir, "metro")
            assert(h.copy_if_exists(path.join(build_dir, "BurnMail.Metro.exe"), path.join(metro_dir, "BurnMail.Metro.exe")),
                "Missing BurnMail.Metro.exe! Run: xmake b ui_windows_metro")
            h.copy_if_exists(path.join(build_dir, "burnmail_core.dll"), path.join(metro_dir, "burnmail_core.dll"))

            -- Fluent 1.0 (XAML Islands)
            local f1_src = path.join(root, "ui/Windows/Fluent1/bin/x64/Release")
            local f1_dir = path.join(stage_dir, "fluent1")
            if os.isfile(path.join(f1_src, "BurnMail.Fluent1.exe")) then
                h.copy_dir_contents(f1_src, f1_dir)
                h.copy_if_exists(path.join(build_dir, "burnmail_core.dll"), path.join(f1_dir, "burnmail_core.dll"))
            else
                print("[win10plus] WARNING: BurnMail.Fluent1.exe not built yet (run: xmake b ui_windows_fluent1)")
            end

            -- Fluent 2.0 (WinUI 3)
            local f2_src = path.join(root, "ui/Windows/Fluent2/bin/x64/Release")
            local f2_dir = path.join(stage_dir, "fluent2")
            if os.isfile(path.join(f2_src, "BurnMail.Fluent2.exe")) then
                h.copy_dir_contents(f2_src, f2_dir)
                h.copy_if_exists(path.join(build_dir, "burnmail_core.dll"), path.join(f2_dir, "burnmail_core.dll"))
            else
                print("[win10plus] WARNING: BurnMail.Fluent2.exe not built yet (run: xmake b ui_windows_fluent2)")
            end

            -- Qt 6 KDE Breeze + windeployqt
            local qt_exe = path.join(build_dir, "BurnMail.Breeze.exe")
            local qt_dir = path.join(stage_dir, "qt")
            if os.isfile(qt_exe) then
                h.copy_if_exists(qt_exe, path.join(qt_dir, "BurnMail.Breeze.exe"))
                h.copy_if_exists(path.join(build_dir, "burnmail_core.dll"), path.join(qt_dir, "burnmail_core.dll"))
                local qt_kit = h.find_qt_mingw_dir()
                if qt_kit then
                    local deploy = path.join(qt_kit, "bin", "windeployqt.exe")
                    if os.isfile(deploy) then
                        os.vrunv(deploy, {"--release", "--no-translations", "--no-opengl-sw", path.join(qt_dir, "BurnMail.Breeze.exe")})
                    end
                    local mdir = h.find_mingw_msvcrt_dir()
                    if mdir then h.copy_mingw_runtime_dlls(qt_dir, mdir) end
                end
            else
                print("[win10plus] WARNING: BurnMail.Breeze.exe not built yet (run: xmake b ui_linux_qtbreeze)")
            end

            -- Compose Multiplatform Desktop app-image
            local cmp_candidates = {
                path.join(root, "ui/ComposeMultiplatform/composeApp/build/compose/binaries/main-release/app/BurnMail"),
                path.join(root, "ui/ComposeMultiplatform/composeApp/build/compose/binaries/main/app/BurnMail")
            }
            local cmp_dir = path.join(stage_dir, "cmp")
            local cmp_found = false
            for _, c in ipairs(cmp_candidates) do
                if os.isfile(path.join(c, "BurnMail.exe")) then
                    h.copy_dir_contents(c, cmp_dir)
                    cmp_found = true
                    break
                end
            end
            if not cmp_found then
                print("[win10plus] WARNING: CMP Desktop app-image not found (run: gradlew :composeApp:createDistributable)")
            else
                -- Ensure portable native JNI & core DLLs sit next to BurnMail.exe inside cmp/
                local jni_src = path.join(root, "ui/ComposeMultiplatform/composeApp/native-libs/windows-x64")
                if os.isdir(jni_src) then
                    h.copy_if_exists(path.join(jni_src, "burnmail_jni.dll"),  path.join(cmp_dir, "burnmail_jni.dll"))
                    h.copy_if_exists(path.join(jni_src, "burnmail_core.dll"), path.join(cmp_dir, "burnmail_core.dll"))
                end
                h.copy_if_exists(path.join(build_dir, "burnmail_core.dll"), path.join(cmp_dir, "burnmail_core.dll"))
            end

            h.archive_dir_zip(stage_dir, out_zip)
            print("[win10plus] Packed -> %s", out_zip)
        end)
    xpack_end()

-- ============================================================================
-- 2. Windows 7–8.1 Legacy Suite (Launcher + Aero / Metro, STRICT msvcrt.dll)
-- ============================================================================
    xpack("burnmail-win7-81")
        set_title("BurnMail for Windows 7 / 8 / 8.1 (msvcrt)")
        set_description("Windows 7 SP1 to 8.1 bundle: Launcher + Aero / Metro linked strictly against msvcrt.dll (zero UCRT dependency)")
        set_author("BurnMail")
        set_company("LinCube")
        set_basename("BurnMail-win7-81-msvcrt-x64-v$(version)")
        set_formats("zip")
        add_targets("burnmail", "burnmail_core", "ui_windows_aero", "ui_windows_metro")

        on_package(function (package)
            assert(has_config("win_msvcrt"),
                "[win7-81] Please configure with msvcrt first: xmake f -m release --win_msvcrt=y")
            local h    = make_helpers(os, path, is_host("windows"))
            local mdir = h.find_mingw_msvcrt_dir()
            assert(mdir, "[win7-81] Could not find MinGW-w64 msvcrt toolchain (D:/msys64/mingw64 or D:/Qt/Tools/mingw*_64)")
            local objdump_exe = path.join(mdir, "bin/objdump.exe")

            local root      = os.projectdir()
            local build_dir = path.join(root, "build/windows/x64/release")
            local stage_dir = path.join(root, "build/xpack/stage/burnmail-win7-81")
            local out_zip   = path.join(package:outputdir(), package:basename() .. ".zip")

            os.rm(stage_dir)
            os.mkdir(stage_dir)

            local launcher_exe = path.join(build_dir, "BurnMail.exe")
            local core_dll     = path.join(build_dir, "burnmail_core.dll")
            local aero_exe     = path.join(build_dir, "BurnMail.Aero.exe")
            local metro_exe    = path.join(build_dir, "BurnMail.Metro.exe")

            assert(os.isfile(launcher_exe), "Missing BurnMail.exe")
            assert(os.isfile(core_dll),     "Missing burnmail_core.dll")
            assert(os.isfile(aero_exe),     "Missing BurnMail.Aero.exe")
            assert(os.isfile(metro_exe),    "Missing BurnMail.Metro.exe")

            -- Strict CRT audit: fail immediately if any UCRT / api-ms-win-crt-* dependency leaks in
            h.assert_no_ucrt(launcher_exe, objdump_exe)
            h.assert_no_ucrt(core_dll,     objdump_exe)
            h.assert_no_ucrt(aero_exe,     objdump_exe)
            h.assert_no_ucrt(metro_exe,    objdump_exe)

            h.copy_if_exists(launcher_exe, path.join(stage_dir, "BurnMail.exe"))
            h.copy_if_exists(core_dll,     path.join(stage_dir, "burnmail_core.dll"))
            h.copy_mingw_runtime_dlls(stage_dir, mdir)
            h.copy_if_exists(path.join(root, "README.md"), path.join(stage_dir, "README.md"))

            local aero_dir = path.join(stage_dir, "aero")
            h.copy_if_exists(aero_exe, path.join(aero_dir, "BurnMail.Aero.exe"))
            h.copy_if_exists(core_dll, path.join(aero_dir, "burnmail_core.dll"))
            h.copy_mingw_runtime_dlls(aero_dir, mdir)

            local metro_dir = path.join(stage_dir, "metro")
            h.copy_if_exists(metro_exe, path.join(metro_dir, "BurnMail.Metro.exe"))
            h.copy_if_exists(core_dll,  path.join(metro_dir, "burnmail_core.dll"))
            h.copy_mingw_runtime_dlls(metro_dir, mdir)

            h.archive_dir_zip(stage_dir, out_zip)
            print("[win7-81] Packed msvcrt bundle -> %s", out_zip)
        end)
    xpack_end()
end

-- ============================================================================
-- 3. Linux Suite (GNOME + KDE Breeze + CMP -> AppImage + tar.gz)
-- ============================================================================
if is_plat("linux") then
    xpack("burnmail-linux")
        set_title("BurnMail for Linux")
        set_description("Linux AppImage & tar.gz bundle: Smart Launcher + GNOME Adwaita / KDE Breeze / Compose Multiplatform")
        set_author("BurnMail")
        set_company("LinCube")
        set_basename("BurnMail-linux-x86_64-v$(version)")
        set_formats("targz")
        add_targets("burnmail", "burnmail_core")

        on_package(function (package)
            local h         = make_helpers(os, path, is_host("windows"))
            local root      = os.projectdir()
            local build_dir = path.join(root, "build/linux/x86_64/release")
            local stage_dir = path.join(root, "build/xpack/stage/burnmail-linux")
            local out_dir   = package:outputdir()
            local out_tgz   = path.join(out_dir, package:basename() .. ".tar.gz")
            local out_ai    = path.join(out_dir, package:basename() .. ".AppImage")

            os.rm(stage_dir)
            os.mkdir(stage_dir)
            os.mkdir(path.join(stage_dir, "lib"))

            -- Native Linux Smart Launcher (`BurnMail`) + fallback shell script
            local launcher_bin = path.join(build_dir, "BurnMail")
            if os.isfile(launcher_bin) then
                h.copy_if_exists(launcher_bin, path.join(stage_dir, "BurnMail"))
                os.vrunv("chmod", {"+x", path.join(stage_dir, "BurnMail")})
            else
                print("[linux] WARNING: Native BurnMail launcher not built yet (run: xmake b burnmail)")
            end
            local launcher_dst = path.join(stage_dir, "burnmail-launcher.sh")
            h.copy_if_exists(path.join(root, "res/linux/burnmail-launcher.sh"), launcher_dst)
            os.vrunv("sed", {"-i", "s/\\r$//", launcher_dst})
            os.vrunv("chmod", {"+x", launcher_dst})
            h.copy_if_exists(path.join(root, "README.md"), path.join(stage_dir, "README.md"))

            local core_so = path.join(build_dir, "libburnmail_core.so")
            if os.isfile(core_so) then
                h.copy_if_exists(core_so, path.join(stage_dir, "lib/libburnmail_core.so"))
            end

            -- GNOME Adwaita
            local gnome_bin = path.join(build_dir, "BurnMail.Gnome")
            if os.isfile(gnome_bin) then
                h.copy_if_exists(gnome_bin, path.join(stage_dir, "gnome/BurnMail.Gnome"))
                h.copy_if_exists(core_so,   path.join(stage_dir, "gnome/libburnmail_core.so"))
                os.vrunv("chmod", {"+x", path.join(stage_dir, "gnome/BurnMail.Gnome")})
            else
                print("[linux] WARNING: BurnMail.Gnome not built yet (run: xmake b ui_linux_gnome)")
            end

            -- KDE Breeze (Qt 6)
            local kde_bin = path.join(build_dir, "BurnMail.Breeze")
            if os.isfile(kde_bin) then
                h.copy_if_exists(kde_bin, path.join(stage_dir, "kde/BurnMail.Breeze"))
                h.copy_if_exists(core_so, path.join(stage_dir, "kde/libburnmail_core.so"))
                os.vrunv("chmod", {"+x", path.join(stage_dir, "kde/BurnMail.Breeze")})
            else
                print("[linux] WARNING: BurnMail.Breeze not built yet (run: xmake b ui_linux_qtbreeze)")
            end

            -- CMP Desktop Linux app-image (only accept Linux binaries, never Windows .exe app-image!)
            local cmp_candidates = {
                path.join(root, "ui/ComposeMultiplatform/composeApp/build/compose/binaries/main-release/app/BurnMail"),
                path.join(root, "ui/ComposeMultiplatform/composeApp/build/compose/binaries/main/app/BurnMail")
            }
            local cmp_linux_found = false
            for _, c in ipairs(cmp_candidates) do
                if os.isfile(path.join(c, "bin/BurnMail")) and not os.isfile(path.join(c, "BurnMail.exe")) then
                    h.copy_dir_contents(c, path.join(stage_dir, "cmp/BurnMail"))
                    cmp_linux_found = true
                    break
                end
            end
            if not cmp_linux_found then
                print("[linux] NOTE: Linux CMP app-image not built yet (build on Linux with JDK 17+: ./gradlew :composeApp:createDistributable)")
            end

            -- Report highest GLIBC symbol versions for transparency
            local function print_max_glibc(bin)
                if not os.isfile(bin) then return end
                local cmd = string.format(
                    "objdump -T '%s' 2>/dev/null | grep -oE 'GLIBC_[0-9]+\\.[0-9]+(\\.[0-9]+)?' | sort -Vu | tail -n 1",
                    bin
                )
                try {
                    function ()
                        local out = os.iorunv("bash", {"-c", cmd})
                        if out then
                            print("[linux] Max GLIBC for %s: %s", path.filename(bin), out:trim())
                        end
                    end
                }
            end
            print_max_glibc(core_so)
            print_max_glibc(gnome_bin)
            print_max_glibc(kde_bin)

            h.archive_dir_targz(stage_dir, out_tgz)
            print("[linux] Packed tar.gz -> %s", out_tgz)

            -- Build standalone AppImage using appimagetool (local cache or PATH)
            local appimagetool = nil
            local cached_tool = path.join(root, "build/xpack/tools/appimagetool-x86_64.AppImage")
            if os.isfile(cached_tool) then
                appimagetool = cached_tool
                os.vrunv("chmod", {"+x", appimagetool})
            else
                try {
                    function ()
                        local found = os.iorunv("which", {"appimagetool"})
                        if found and #found:trim() > 0 then
                            appimagetool = found:trim()
                        end
                    end
                }
            end

            if appimagetool then
                -- Build AppDir inside /tmp to avoid WSL DrvFS symlink/exec permission quirks
                local appdir = "/tmp/burnmail-linux-AppDir"
                os.vrunv("rm", {"-rf", appdir})
                os.vrunv("mkdir", {"-p", appdir .. "/usr/bin", appdir .. "/usr/lib", appdir .. "/usr/share/applications", appdir .. "/usr/share/icons/hicolor/256x256/apps"})

                os.vrunv("cp", {"-a", stage_dir .. "/.", appdir .. "/"})
                if os.isfile(launcher_bin) then
                    os.vrunv("cp", {launcher_bin, appdir .. "/usr/bin/BurnMail"})
                    os.vrunv("chmod", {"+x", appdir .. "/usr/bin/BurnMail"})
                end
                os.vrunv("cp", {launcher_dst, appdir .. "/usr/bin/burnmail-launcher.sh"})
                os.vrunv("chmod", {"+x", appdir .. "/usr/bin/burnmail-launcher.sh"})

                local apprun_dst = appdir .. "/AppRun"
                os.vrunv("cp", {path.join(root, "res/linux/AppRun"), apprun_dst})
                os.vrunv("sed", {"-i", "s/\\r$//", apprun_dst})
                os.vrunv("chmod", {"+x", apprun_dst})

                local desktop_src = path.join(root, "res/linux/burnmail.desktop")
                os.vrunv("cp", {desktop_src, appdir .. "/top.lincube.BurnMail.desktop"})
                os.vrunv("cp", {desktop_src, appdir .. "/usr/share/applications/top.lincube.BurnMail.desktop"})

                local logo_svg = path.join(root, "res/brand/burnmail-logo.svg")
                os.vrunv("cp", {logo_svg, appdir .. "/burnmail.svg"})
                try {
                    function ()
                        os.vrunv("rsvg-convert", {"-w", "256", "-h", "256", logo_svg, "-o", appdir .. "/burnmail.png"})
                        os.vrunv("cp", {appdir .. "/burnmail.png", appdir .. "/.DirIcon"})
                        os.vrunv("cp", {appdir .. "/burnmail.png", appdir .. "/usr/share/icons/hicolor/256x256/apps/burnmail.png"})
                    end
                }

                os.mkdir(out_dir)
                if os.isfile(out_ai) then os.rm(out_ai) end

                -- Use /tmp tool copy on Linux native FS so APPIMAGE_EXTRACT_AND_RUN works smoothly
                local tool_run = "/tmp/appimagetool-x86_64.AppImage"
                os.vrunv("cp", {appimagetool, tool_run})
                os.vrunv("chmod", {"+x", tool_run})
                os.vrunv("env", {"APPIMAGE_EXTRACT_AND_RUN=1", "ARCH=x86_64", tool_run, "--no-appstream", appdir, out_ai})
                os.vrunv("chmod", {"+x", out_ai})
                print("[linux] Packed AppImage -> %s", out_ai)
            else
                print("[linux] WARNING: appimagetool not found; skipped AppImage (place at build/xpack/tools/appimagetool-x86_64.AppImage)")
            end
        end)
    xpack_end()
end

-- ============================================================================
-- 4. Android Suite (Compose Multiplatform APK)
-- ============================================================================
xpack("burnmail-android")
    set_title("BurnMail for Android (CMP)")
    set_description("Compose Multiplatform Android package (MD2 / MD3 / MD3 Expressive + Typst + IMAP IDLE Foreground Service)")
    set_author("BurnMail")
    set_company("LinCube")
    set_basename("BurnMail-android-v$(version)")
    set_formats("zip")

    on_package(function (package)
        local h       = make_helpers(os, path, is_host("windows"))
        local root    = os.projectdir()
        local rel_apk = path.join(root, "ui/ComposeMultiplatform/composeApp/build/outputs/apk/release/composeApp-release.apk")
        local dbg_apk = path.join(root, "ui/ComposeMultiplatform/composeApp/build/outputs/apk/debug/composeApp-debug.apk")
        local apk     = os.isfile(rel_apk) and rel_apk or dbg_apk
        assert(os.isfile(apk),
            "[android] No APK found! Build with: cd ui/ComposeMultiplatform && ./gradlew :composeApp:assembleRelease (or assembleDebug)")

        local stage_dir = path.join(root, "build/xpack/stage/burnmail-android")
        local out_zip   = path.join(package:outputdir(), package:basename() .. ".zip")
        os.rm(stage_dir)
        os.mkdir(stage_dir)

        local apk_name = (apk == rel_apk) and "BurnMail-release.apk" or "BurnMail-debug.apk"
        h.copy_if_exists(apk, path.join(stage_dir, apk_name))
        h.copy_if_exists(path.join(root, "README.md"), path.join(stage_dir, "README.md"))
        h.archive_dir_zip(stage_dir, out_zip)
        print("[android] Packed %s -> %s", apk_name, out_zip)
    end)
xpack_end()
