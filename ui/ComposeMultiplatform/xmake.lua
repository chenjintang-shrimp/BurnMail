-- BurnMail Compose Multiplatform Native JNI Bridge (`burnmail_jni`)
-- Compiles `burnmail_jni.dll` / `libburnmail_jni.so` / `libburnmail_jni.dylib`
-- for Desktop JVM and Android NDK, linking directly against `burnmail_core`.

local function find_jdk_include()
    local candidates = {}
    local jh = os.getenv("JAVA_HOME")
    if jh and #jh > 0 then table.insert(candidates, jh) end
    if is_plat("windows") then
        for _, d in ipairs(os.dirs("C:/Program Files/Java/jdk-*")) do
            table.insert(candidates, d)
        end
        for _, d in ipairs(os.dirs("C:/Program Files/Eclipse Adoptium/jdk-*")) do
            table.insert(candidates, d)
        end
        table.insert(candidates, "C:/Program Files/Java/latest")
    elseif is_plat("macosx") then
        table.insert(candidates, "/Applications/Android Studio.app/Contents/jbr/Contents/Home")
        for _, d in ipairs(os.dirs("/Library/Java/JavaVirtualMachines/*/Contents/Home")) do
            table.insert(candidates, d)
        end
    else
        table.insert(candidates, "/usr/lib/jvm/default")
        for _, d in ipairs(os.dirs("/usr/lib/jvm/java-*")) do
            table.insert(candidates, d)
        end
    end
    for _, root in ipairs(candidates) do
        local inc = path.join(root, "include")
        if os.isfile(path.join(inc, "jni.h")) then
            return inc
        end
    end
    return nil
end

target("burnmail_jni")
    set_kind("shared")
    set_default(false)
    add_deps("burnmail_core")
    add_files("native/burnmail_jni.cpp")
    set_languages("cxx20")

    if is_plat("android") then
        -- Android NDK sysroot already provides <jni.h>
        add_syslinks("log")
        after_build(function (target)
            local abi = target:arch()
            local out_dir = path.join(os.scriptdir(), "composeApp/src/androidMain/jniLibs", abi)
            os.mkdir(out_dir)
            os.cp(target:targetfile(), path.join(out_dir, path.filename(target:targetfile())))
            local core = target:dep("burnmail_core")
            if core and os.isfile(core:targetfile()) then
                os.cp(core:targetfile(), path.join(out_dir, path.filename(core:targetfile())))
            end
            local ndk = get_config("ndk")
            if ndk and #ndk > 0 then
                local triple = (abi == "arm64-v8a") and "aarch64-linux-android" or "x86_64-linux-android"
                for _, stl in ipairs(os.files(path.join(ndk, "toolchains/llvm/prebuilt/*/sysroot/usr/lib", triple, "libc++_shared.so"))) do
                    os.cp(stl, path.join(out_dir, "libc++_shared.so"))
                    break
                end
            end
        end)
    else
        on_load(function (target)
            local inc = find_jdk_include()
            if inc then
                target:add("includedirs", inc)
                if is_plat("windows") then
                    target:add("includedirs", path.join(inc, "win32"))
                elseif is_plat("macosx") then
                    target:add("includedirs", path.join(inc, "darwin"))
                else
                    target:add("includedirs", path.join(inc, "linux"))
                end
            end
        end)
        if is_plat("windows") then
            add_syslinks("ole32", "shell32", "user32")
        elseif is_plat("linux") then
            add_rpathdirs("$ORIGIN")
        end
        after_build(function (target)
            local plat_tag = is_plat("windows") and "windows-x64"
                or (is_plat("macosx") and ("macos-" .. target:arch()) or ("linux-" .. target:arch()))
            local out_dir = path.join(os.scriptdir(), "composeApp/native-libs", plat_tag)
            os.mkdir(out_dir)
            os.cp(target:targetfile(), path.join(out_dir, path.filename(target:targetfile())))
            local core = target:dep("burnmail_core")
            if core and os.isfile(core:targetfile()) then
                os.cp(core:targetfile(), path.join(out_dir, path.filename(core:targetfile())))
            end
        end)
    end
target_end()
