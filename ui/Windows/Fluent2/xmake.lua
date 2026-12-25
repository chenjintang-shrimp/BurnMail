-- Windows 11 Fluent 2.0 (C++/WinRT + WinUI 3) sub-workspace
-- Orchestrated by root xmake.lua: builds burnmail_core first, then dispatches native MSBuild.

if is_plat("windows") then
    target("ui_windows_fluent2")
        set_kind("phony")
        set_default(false)
        add_deps("burnmail_core")

        on_build(function (target)
            import("detect.sdks.find_vstudio")
            import("lib.detect.find_program")

            local ui_dir = path.join(os.projectdir(), "ui", "Windows", "Fluent2")
            local vcxproj = path.join(ui_dir, "BurnMail.Fluent2.vcxproj")
            local packages_dir = path.join(ui_dir, "packages")

            -- Restore WinUI 3 NuGet packages if not yet cached
            if not os.isdir(path.join(packages_dir, "Microsoft.WindowsAppSDK.1.6.250205002"))
                or not os.isdir(path.join(packages_dir, "Microsoft.Web.WebView2.1.0.2903.40")) then
                local nuget = find_program("nuget", {
                    paths = {path.join(os.getenv("USERPROFILE") or "", ".local", "bin")},
                    check = function () return true end
                })
                assert(nuget, "nuget.exe not found in PATH")
                os.execv(nuget, {"restore", path.join(ui_dir, "packages.config"), "-PackagesDirectory", packages_dir})
            end

            -- Auto-detect MSBuild via xmake's built-in Visual Studio detector
            local msbuild_exe
            local vsinfo = find_vstudio()
            if vsinfo then
                for _, v in pairs(vsinfo) do
                    local candidate = v.vcvarsall and path.join(path.directory(path.directory(path.directory(v.vcvarsall.x64 and v.vcvarsall.x64.VSInstallDir or ""))), "MSBuild", "Current", "Bin", "MSBuild.exe")
                    if v.vcvarsall and v.vcvarsall.x64 and v.vcvarsall.x64.VSInstallDir then
                        candidate = path.join(v.vcvarsall.x64.VSInstallDir, "MSBuild", "Current", "Bin", "MSBuild.exe")
                    end
                    if candidate and os.isfile(candidate) then
                        msbuild_exe = candidate
                        break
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
                "/p:Configuration=" .. config,
                "/p:Platform=x64",
                "/p:BurnMailCoreIncludeDir=" .. path.join(os.projectdir(), "include"),
                "/p:BurnMailCoreLibDir=" .. path.directory(core_dll),
                "/p:BurnMailCoreDllPath=" .. core_dll
            })
        end)

        on_run(function (target)
            local config = is_mode("debug") and "Debug" or "Release"
            local exe = path.join(os.projectdir(), "ui", "Windows", "Fluent2", "bin", "x64", config, "BurnMail.Fluent2.exe")
            assert(os.isfile(exe), "BurnMail.Fluent2.exe not built yet. Run `xmake build ui_windows_fluent2` first.")
            os.execv(exe, {})
        end)
    target_end()
end
