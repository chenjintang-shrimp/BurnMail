-- Windows 10 UWP Fluent 1.0 (Win32 + UWP XAML Islands / C++/WinRT + Inbox Windows.UI.Xaml)
-- Orchestrated by root xmake.lua: builds burnmail_core first, then dispatches native MSBuild.

if is_plat("windows") then
    target("ui_windows_fluent1")
        set_kind("phony")
        set_default(false)
        add_deps("burnmail_core")

        on_build(function (target)
            import("detect.sdks.find_vstudio")
            import("lib.detect.find_program")

            local ui_dir = path.join(os.projectdir(), "ui", "Windows", "Fluent1")
            local vcxproj = path.join(ui_dir, "BurnMail.Fluent1.vcxproj")

            local msbuild_exe
            local vsinfo = find_vstudio()
            if vsinfo then
                for _, v in pairs(vsinfo) do
                    if v.vcvarsall and v.vcvarsall.x64 and v.vcvarsall.x64.VSInstallDir then
                        local candidate = path.join(v.vcvarsall.x64.VSInstallDir, "MSBuild", "Current", "Bin", "MSBuild.exe")
                        if os.isfile(candidate) then
                            msbuild_exe = candidate
                            break
                        end
                    end
                end
            end
            msbuild_exe = msbuild_exe or find_program("MSBuild.exe", {check = function () return true end})
            assert(msbuild_exe, "MSBuild.exe not found in Visual Studio installation")

            local core = target:dep("burnmail_core")
            local core_dll = path.absolute(core:targetfile())
            local config = is_mode("debug") and "Debug" or "Release"

            os.execv(msbuild_exe, {
                vcxproj,
                "/m",
                "/nologo",
                "/p:Configuration=" .. config,
                "/p:Platform=x64",
                "/p:BurnMailCoreIncludeDir=" .. path.join(os.projectdir(), "include"),
                "/p:BurnMailCoreLibDir=" .. path.directory(core_dll),
                "/p:BurnMailCoreDllPath=" .. core_dll
            })
        end)

        on_run(function (target)
            local config = is_mode("debug") and "Debug" or "Release"
            local exe = path.join(os.projectdir(), "ui", "Windows", "Fluent1", "bin", "x64", config, "BurnMail.Fluent1.exe")
            assert(os.isfile(exe), "BurnMail.Fluent1.exe not built yet. Run `xmake build ui_windows_fluent1` first.")
            os.execv(exe, {})
        end)
    target_end()
end
