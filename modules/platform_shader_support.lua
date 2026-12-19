local xrgui_dir = path.absolute(path.join(os.scriptdir(), ".."))
if not is_plat("windows", "mingw", "macosx", "iphoneos", "appletvos", "watchos") then
    add_requires("openssl")
end

target("xrgui.platform.shader_support")
    set_kind("moduleonly")
    set_default(false)
    if is_plat("windows", "mingw") then
        add_syslinks("bcrypt", {public = true})
    elseif not is_plat("macosx", "iphoneos", "appletvos", "watchos") then
        add_packages("openssl", {public = true})
    end
    set_languages("c++23")
    set_policy("build.c++.modules", true)
    set_policy("build.c++.modules.std", true)
    add_files(path.join(xrgui_dir, "src/platform/sha256.ixx"), {public = true})
    add_files(path.join(xrgui_dir, "src/platform/file_publish.ixx"), {public = true})
target_end()
