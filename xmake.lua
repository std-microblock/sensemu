set_project("sensemu")
set_version("0.1.0")
set_languages("c++17", "c17")

add_rules("mode.debug", "mode.release")

-- Resolve TouchIP inference package from xmake repository (env TOUCHIP_REPO -> local ../touchip -> GitHub)
local touchip_repo = os.getenv("TOUCHIP_REPO")
if not touchip_repo or #touchip_repo == 0 then
    touchip_repo = os.isdir("../touchip") and "../touchip" or "https://github.com/std-microblock/touchip.git"
end
add_repositories("touchip-repo " .. touchip_repo)
add_requires("touchip")

local sh_root = "third_party/shadowhook/shadowhook/src/main/cpp"

target("shadowhook_static")
    set_kind("static")
    set_languages("c17")
    add_includedirs(
        sh_root,
        sh_root .. "/include",
        sh_root .. "/common",
        sh_root .. "/third_party/xdl",
        sh_root .. "/third_party/bsd",
        sh_root .. "/third_party/lss",
        {public = true}
    )
    add_files(
        sh_root .. "/*.c",
        sh_root .. "/common/*.c",
        sh_root .. "/third_party/*/*.c"
    )
    remove_files(sh_root .. "/sh_jni.c")
    if is_arch("arm64-v8a", "arm64") then
        add_includedirs(sh_root .. "/arch/arm64", {public = true})
        add_files(sh_root .. "/arch/arm64/*.c", sh_root .. "/arch/arm64/*.S")
    elseif is_arch("armeabi-v7a", "arm") then
        add_includedirs(sh_root .. "/arch/arm", {public = true})
        add_files(sh_root .. "/arch/arm/*.c", sh_root .. "/arch/arm/*.S")
    end
    add_cflags("-fPIC", "-fno-exceptions", "-Wno-unused-parameter", "-DSEMU_NO_LINKER_HOOK=1")
    if is_mode("release") then
        set_optimize("smallest")
    end

target("sensemu")
    set_kind("shared")
    set_languages("c++17")
    add_deps("shadowhook_static")
    add_packages("touchip")
    add_includedirs("native")
    add_files(
        "native/physics/physics_engine.cpp",
        "native/ml/touchip_stream.cpp",
        "native/hook/sensor_hook.cpp",
        "native/hook/input_hook.cpp",
        "native/control/control_server.cpp",
        "native/jni_bridge.cpp"
    )
    add_syslinks("log")
    if is_plat("android") then
        set_runtimes("c++_static")
        add_ldflags("-Wl,-z,max-page-size=16384", "-Wl,--exclude-libs,ALL", {force = true})
    end
    if is_mode("release") then
        set_optimize("fastest")
        set_strip("all")
    end

target("sensemu_verify")
    set_kind("shared")
    set_languages("c++17")
    add_includedirs("native")
    add_files("native/verify/verify_jni.cpp")
    add_syslinks("log", "android")
    if is_plat("android") then
        set_runtimes("c++_static")
        add_ldflags("-Wl,-z,max-page-size=16384", "-Wl,--exclude-libs,ALL", {force = true})
    end
    if is_mode("release") then
        set_optimize("fastest")
        set_strip("all")
    end
