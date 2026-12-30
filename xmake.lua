local current_dir = os.scriptdir()
local root_dir = os.projectdir()
local is_host_project = path.absolute(current_dir) == path.absolute(root_dir)
local magic_enum_dir = path.join(current_dir, "external/magic_enum")

if is_host_project then
    set_project("xrgui")
    set_version("0.1.0")

    add_rules("mode.debug", "mode.release")
    set_arch("x64")
    set_encodings("utf-8")

    if os.getenv("GITHUB_ACTIONS") ~= "true" then
        set_symbols("debug", "embed")
        set_strip("debug")
    end

    add_vectorexts("avx", "avx2")
    set_policy("build.warning", true)

    if is_plat("windows") then
        set_runtimes(is_mode("debug") and "MDd" or "MD")
    else
        set_runtimes("c++_shared")
    end
end

-- Header-unit workaround is a project-wide compiler requirement. Apply it to
-- every target (including included projects), using the resolved compiler rather
-- than the configured toolchain name so automatic MSVC selection works too.
rule("xrgui.msvc_header_units")
    on_config(function (target)
        if target:has_tool("cxx", "cl") then
            target:add("defines", "XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE", {public = true})
        end
    end)
rule_end()
add_rules("xrgui.msvc_header_units")

-- used for react flow redirect
set_config("spec_mo_yanxi_utility_path", path.join(current_dir, "external/mo_yanxi_vulkan_wrapper/external/mo_yanxi_utility"))

includes("modules/graphic_types.lua")
includes("modules/platform_shader_support.lua")
includes(
    "external/mo_yanxi_vulkan_wrapper/xmake.lua",
    "external/mo_yanxi_react_flow/xmake.lua",
    "external/shader_builder/xmake.lua"
)

target("xrgui.shader")
    set_kind("static")
    set_default(false)
    set_languages("c++23")
    set_policy("build.c++.modules", true)
    add_deps("xrgui.graphic.types", "mo_yanxi.vulkan_wrapper", "mo_yanxi.shader_builder.types", {public = true})
    add_packages("spirv-reflect", {public = true})
    add_files("src/graphic/shader_schema.ixx", "src/graphic/shader_definition.ixx", "src/graphic/shader_reflect.ixx", {public = true})
    add_deps("xrgui.platform.shader_support")
target_end()

target("xrgui.render_graph")
    set_kind("static")
    set_default(false)
    set_languages("c++23")
    set_policy("build.c++.modules", true)
    add_deps("xrgui.shader", "xrgui.image_storage", {public = true})
    add_includedirs("./external/plf_hive", {public = true})
    add_files("src/graphic/render_graph/*.ixx", {public = true})
    add_files("src/graphic/render_graph/*.cpp")
target_end()

target("xrgui.render_effects")
    set_kind("moduleonly")
    set_default(false)
    set_languages("c++23")
    set_policy("build.c++.modules", true)
    add_deps("xrgui.render_graph", "xrgui.shaders", {public = true})
    add_files("src/graphic/render_effects/*.ixx", {public = true})
target_end()

if not is_host_project then
    target("mo_yanxi.vulkan_wrapper.test")
        set_enabled(false)
        set_default(false)
    target_end()
end

add_requires("freetype")
add_requires("harfbuzz", { configs = { cxflags = "-DHB_NO_MT" } })
add_requires("nanosvg", "spirv-reflect", "gtl", "glfw", "miniaudio")
add_requires("mimalloc v3.2.8")
add_requires("simdutf", { optional = true })
add_requires("toml++")

if is_host_project then
    add_requires("gtest")
end

-- Concrete atlas storage is shared by the registry and frame scheduler.
-- Keep it below the GUI/atlas frontend so recorded draws need no type erasure.
target("xrgui.image_storage")
    set_kind("static")
    set_default(false)
    set_languages("c++latest")
    set_policy("build.c++.modules", true)
    add_cxflags("/bigobj", {tools = "cl"})
    add_deps("mo_yanxi.utility", "mo_yanxi.vulkan_wrapper", {public = true})
    add_packages("mimalloc", {public = true})
    add_includedirs("./external/include/vendor/xenium", {public = true})
    add_defines("MO_YANXI_ALLOCATOR_2D_USE_STD_MODULE", "MO_YANXI_ALLOCATOR_2D_HAS_MATH_VECTOR2", {public = true})
    add_files("./external/allocator2d/include/mo_yanxi/allocator2d.ixx", {public = true})
    add_files("src/graphic/image/image_memory.ixx", "src/graphic/image/image_view_registry*.ixx",
              "src/graphic/image/recorded_command.ixx", {public = true})
    add_files("src/graphic/image/image_memory.cpp", "src/graphic/image/image_view_registry*.cpp")
target_end()

local function add_xrgui_target_options()
    set_policy("build.c++.modules", true)
    set_languages("c++latest")
    set_warnings("all", "pedantic")
    add_cxflags("/bigobj", {tools = "cl"})
end

local function add_gui_assets()

    on_config(function (target)
        import("core.project.config")
        local my_res_inc = path.join(config.builddir(), ".assets", "includes")

        -- 提前创建目录，防止编译器因为目录不存在而忽略该包含路径
        if not os.isdir(my_res_inc) then
            os.mkdir(my_res_inc)
        end

        -- 确保编译器的搜索路径中包含此目录
        target:add("includedirs", my_res_inc, {public = true})

        local summary_header_path = path.join(my_res_inc, "assets_summary.h")
        if not os.isfile(summary_header_path) then
            io.writefile(summary_header_path, "#pragma once\n// Generated placeholder\n")
        end
    end)

    before_build(function (target)
        import("core.project.config")
        local my_res_inc = path.join(config.builddir(), ".assets", "includes")
        local summary_header_path = path.join(my_res_inc, "assets_summary.h")

        local summary_lines = { "#pragma once\n" }

        local src_basedir = path.join(current_dir, "properties/assets_raw/gen")
        -- Normalize and embed before any module can include assets_summary.h,
        -- including the first build where the generated SVG tree is absent.
        import("utils.binary.bin2c")
        local raw = path.join(current_dir, "properties/assets_raw")
        for _, file in ipairs(os.files(path.join(raw, "icons/**.svg"))) do
            local dst = path.join(src_basedir, path.relative(file, raw))
            if not os.isfile(dst) or os.mtime(dst) < os.mtime(file) then
                os.vrunv("py", {path.join(raw, "svg_normalize.py"), "-i", path.join(raw, "icons"),
                                "-o", path.join(src_basedir, "icons")})
                break
            end
        end
        local svg_files = os.files(path.join(src_basedir, "**.svg"))
        table.sort(svg_files)

        for _, file in ipairs(svg_files) do
            local rel_path = path.relative(file, src_basedir)
            local inc_path = (rel_path .. ".h"):gsub("\\", "/")

            local header = path.join(my_res_inc, inc_path)
            if not os.isfile(header) or os.mtime(header) < os.mtime(file) then
                os.mkdir(path.directory(header))
                bin2c(file, header)
            end

            local dir = path.directory(rel_path)
            local ns_decl, ns_close = "", ""
            if dir and dir ~= "." and dir ~= "" then
                local ns_name = dir:gsub("[\\/]", "::"):gsub("[%.%-]", "_")
                ns_decl = "namespace " .. ns_name .. " {\n"
                ns_close = "} // namespace " .. ns_name .. "\n"
            end

            local var_name = path.filename(rel_path):gsub("[%.%-]", "_")
            table.insert(summary_lines, string.format([[
        %s
        constexpr inline char %s[] = {
        #include "%s"
        };
        %s]], ns_decl, var_name, inc_path, ns_close))
        end

        local new_content = table.concat(summary_lines, "\n")
        if io.readfile(summary_header_path) ~= new_content then
            print("updating " .. summary_header_path)
            io.writefile(summary_header_path, new_content)
        end
    end)

end

local function shared_target()
    add_xrgui_target_options()
    set_kind("static")
    set_default(false)
    set_policy("build.fence", true)
    set_policy("build.c++.modules.reuse", false)
    add_includedirs("external/include", "external/plf_hive", "external/small_vector/source/include", {public=true})
    add_defines('MO_YANXI_LOG_SOURCE_ROOT="' .. root_dir:gsub("\\", "/") .. '/"', {public=true})
end

target("xrgui.foundation")
    shared_target()
    add_deps("mo_yanxi.utility", {public=true})
    add_packages("freetype", "nanosvg", {public=true})
    add_includedirs(path.join(magic_enum_dir, "include"), {public=true})
    add_files(path.join(magic_enum_dir, "module/magic_enum.cppm"), {public=true})
    if is_plat("windows") then add_syslinks("ole32", {public=true}) end
    for _, unit in ipairs({"graphic/color", "graphic/image/graphic.bitmap", "io.image",
                            "graphic/msdf/core", "graphic/msdf/geometry", "graphic/msdf/coloring",
                            "graphic/msdf/freetype", "graphic/msdf/gpu_pack", "graphic/msdf",
                            "font/font", "log/log", "platform/platform", "platform/thread"}) do
        local base = path.join(current_dir, "src", unit)
        add_files(base .. ".ixx", {public=true})
        if os.isfile(base .. ".cpp") then add_files(base .. ".cpp") end
    end
target_end()

target("xrgui.msdf.gpu")
    shared_target()
    add_deps("xrgui.foundation", "mo_yanxi.vulkan_wrapper", {public=true})
    add_defines('MO_YANXI_MSDF_SPV_DIR="' .. path.join(current_dir, "properties/assets/shader/spv"):gsub("\\", "/") .. '"')
    add_files("src/graphic/msdf/gpu.ixx", {public=true})
    add_files("src/graphic/msdf/gpu.cpp")
target_end()

target("xrgui.atlas")
    shared_target()
    add_deps("xrgui.foundation", "xrgui.msdf.gpu", "xrgui.image_storage", "xrgui.graphic.types", {public=true})
    add_packages("gtl", {public=true})
    add_files("src/graphic/image/image_atlas*.ixx", "src/graphic/image/image_region*.ixx", {public=true})
    add_files("src/graphic/image/image_atlas*.cpp")
target_end()

target("xrgui.gui")
    shared_target()
    add_deps("xrgui.atlas", "mo_yanxi.react_flow", {public=true})
    add_packages("harfbuzz", "simdutf", "toml++", "glfw", {public=true})
    add_defines("MO_YANXI_DATA_FLOW_DISABLE_THREAD_CHECK", {public=true})
    if is_plat("windows") then add_syslinks("advapi32", "imm32", "shell32", "user32", {public=true}) end
    for _, dir in ipairs({"gui", "audio", "behavior", "i18n", "util", "font", "graphic/instruction_draw"}) do
        add_files("src/" .. dir .. "/**.ixx", {public=true})
        if #os.files(path.join(current_dir,"src",dir,"**.cpp")) > 0 then add_files("src/" .. dir .. "/**.cpp") end
    end
    remove_files("src/font/font.ixx", "src/font/font.cpp","src/graphic/instruction_draw/batch.backend.ixx")
    add_files("src/*.ixx","src/platform/memory.ixx","src/platform/glfw.ixx","src/platform/font.ixx","src/graphic/hlsl_alias.ixx","src/graphic/gradient.ixx","src/graphic/camera2.ixx","src/graphic/grid_generator.ixx", {public=true})
    remove_files("src/io.image.ixx")
    add_files("gui.config/default/style/**.ixx", "gui.config/default/example.constants.ixx","gui.config/default/gui.assets.ixx", {public=true})
    add_files("gui.config/default/style/**.cpp", "gui.config/default/gui.assets.cpp")
    add_gui_assets()
target_end()

-- Compatibility stack: only compile the application and renderer pieces
-- that are not already owned by the shared libraries.
local function add_xrgui_core_deps()
    add_deps("xrgui.gui", "xrgui.render_graph", "xrgui.shaders", {public = true})
    add_packages("spirv-reflect", {public = true})
    add_files("src/graphic/compositor/**.ixx", "src/graphic/shaderc.ixx",
              "src/graphic/instruction_draw/batch.backend.ixx", {public=true})
    add_files("src/vectorization_check.cpp", "src/graphic/image/concurrentqueue.thread_exit.cpp")
end

local function add_xrgui_default_stack()
    add_xrgui_core_deps()

    add_packages("glfw", {public = true})
    add_packages("miniaudio")
    add_files("src.backends/universal/**.ixx", {public = true})
    add_files("src.backends/miniaudio/**.ixx", {public = true})
    add_files("src.backends/miniaudio/**.cpp")
    add_files("src.backends/vulkan/**.ixx", {public = true})
    add_files("src.backends/vulkan/**.cpp")
    add_files("src.backends/vulkan_glfw/**.ixx", {public = true})
    add_files("src.backends/vulkan_glfw/**.cpp")

    add_files("gui.config/default/*.ixx", {public=true})
    add_files("gui.config/default/*.cpp")
    remove_files("gui.config/default/example.constants.ixx", "gui.config/default/gui.assets.ixx",
                 "gui.config/default/gui.assets.cpp")

    after_build(function (target)
        local dst_dir = target:targetdir()
        os.cp(path.join(current_dir, "properties/assets"), dst_dir, {copy_if_different = true})
        os.cp(path.join(current_dir, "properties/vk_layer_settings.txt"), dst_dir, {copy_if_different = true})
    end)

    if is_mode("release") then
        set_policy("build.optimization.lto", true)
    end
    if is_plat("windows") then
        add_syslinks("advapi32", "imm32", "ole32", "shell32", "user32", {public = true})
    end
end

target("xrgui.generate_shaders")
    set_kind("phony")
    set_default(false)
    set_policy("build.fence", true)
    add_deps("shader_builder", {inherit = false})
    on_prepare(function (target)
        import("core.project.project")
        import("private.action.build.target", {alias = "build_target"})
        local builder = project.target("shader_builder")
        -- The builder's fence completes its module scan in the outer prepare graph.
        -- Build the tool before generating interfaces needed by consumer scans.
        build_target.run_targetjobs({builder}, {job_kind = "build"})
        local config_path = path.join(current_dir, "properties/assets_raw/shader/config.toml")
        os.vrunv(path.absolute(builder:targetfile()), {config_path}, {curdir = path.directory(config_path)})
    end)
target_end()

target("xrgui.shaders")
    set_kind("moduleonly")
    set_default(false)
    set_languages("c++23")
    set_policy("build.c++.modules", true)
    add_deps("mo_yanxi.shader_builder.types", {public = true})
    add_deps("xrgui.generate_shaders", {inherit = false})
    add_files("build/generated/shaders/xrgui.ixx", {public = true, always_added = true})
    on_load(function (target)
        local interfaces = import("modules.shader_interfaces", {rootdir = current_dir})
        interfaces.add(target, path.join(current_dir, "properties/assets_raw/shader/config.toml"),
            path.join(current_dir, "build/generated/shaders/xrgui.ixx"))
    end)
target_end()

target("xrgui.default")
    -- Match xrgui.gui's isolated MSVC header units and transitive IFC graph.
    set_policy("build.fence", true)
    set_policy("build.c++.modules.reuse", false)
    set_kind("object")
    add_xrgui_target_options()

    add_xrgui_default_stack()
target_end()

if is_host_project then
    target("xrgui.example")
        set_kind("binary")
        set_extension(".exe")
        add_xrgui_target_options()

        add_xrgui_default_stack()

        add_files("src.examples/**.ixx", {public = true})
        add_files("src.examples/**.cpp")
    target_end()

    target("xrgui.hello")
        set_kind("binary")
        set_extension(".exe")
        add_xrgui_target_options()

        add_xrgui_default_stack()

        add_files("src.hello/**.cpp")
    target_end()

    target("xrgui.tests")
        set_kind("binary")
        set_extension(".exe")
        add_xrgui_target_options()

        add_deps("mo_yanxi.utility", "mo_yanxi.react_flow")
        add_packages("gtest")
        add_packages("gtl", {public = true})
        add_packages("toml++", {public = true})
        add_includedirs("./external/plf_hive")
        add_includedirs(path.join(magic_enum_dir, "include"), {public = true})
        add_files(path.join(magic_enum_dir, "module/magic_enum.cppm"), {
            public = true
        })
        add_files("src/util/csv.ixx", {public = true})
        add_files("src/util/double_buffer.ixx", {public = true})
        add_files("src/util/fixed_vector.ixx", {public = true})
        add_files("src/util/resource_manager.ixx", {public = true})
        add_files("src/util/unicode.ixx", {public = true})
        add_files("src/util/vector_string.ixx", {public = true})
        add_files("src/audio/audio.ixx", {public = true})
        add_files("src/audio/audio.cpp")
        add_files("src/gui/core/misc/gui.sound.manager.ixx", {public = true})
        add_files("src/gui/core/misc/inout_animator.ixx", {public = true})
        add_files("src/gui/core/misc/gui.slider_logic.ixx", {public = true})
        add_files("src/audio/audio_resource.ixx", {public = true})
        add_files("src/i18n/text_tree.ixx", {public = true})
        add_files("src/i18n/text_tree.react_flow.ixx", {public = true})
        add_files("src/i18n/text_tree.toml.ixx", {public = true})
        add_files("src/i18n/text_tree.toml.cpp")
        add_files("src.tests/**.cpp")
    target_end()
end

if is_host_project then
    local function run_xrgui_doctor()
        import("lib.detect.find_tool")

        local ok = true

        local function status(name, passed, detail)
            if passed then
                cprint("${color.success}[ok]${clear} %s%s", name, detail and (" - " .. detail) or "")
            else
                cprint("${color.error}[missing]${clear} %s%s", name, detail and (" - " .. detail) or "")
                ok = false
            end
        end

        local function info(name, detail)
            cprint("${bright}[info]${clear} %s%s", name, detail and (" - " .. detail) or "")
        end

        local shader_files = os.files(path.join(current_dir, "properties/assets/shader/spv/*.spv"))
        local icon_files = os.files(path.join(current_dir, "properties/assets_raw/gen/icons/**.svg"))

        status("VULKAN_SDK", os.getenv("VULKAN_SDK") ~= nil, os.getenv("VULKAN_SDK") or "install Vulkan SDK 1.4+")

        local cl = find_tool("cl")
        status("MSVC cl", cl ~= nil, cl and cl.program or "run from a Developer PowerShell or install latest MSVC")

        local py = find_tool("py") or find_tool("python")
        if #icon_files > 0 and py == nil then
            info("Python launcher", "not on PATH; existing generated shaders and icons are available")
        else
            status("Python launcher", py ~= nil, py and py.program or "install Python 3.11+ when regenerating icon assets")
        end

        local node = find_tool("node")
        if #icon_files > 0 and node == nil then
            info("Node.js", "not on PATH; existing generated icons are available")
        else
            status("Node.js", node ~= nil, node and node.program or "install Node.js for icon generation")
        end

        local has_vma = os.isfile(path.join(current_dir, "external/mo_yanxi_vulkan_wrapper/external/VulkanMemoryAllocator/include/vk_mem_alloc.h"))
        status("VulkanMemoryAllocator submodule", has_vma, has_vma and "available" or "run git submodule update --init --recursive")
        local has_vk_wrapper = os.isfile(path.join(current_dir, "external/mo_yanxi_vulkan_wrapper/xmake.lua"))
        status("mo_yanxi_vulkan_wrapper submodule", has_vk_wrapper, has_vk_wrapper and "available" or "run git submodule update --init --recursive")

        status("generated shaders", #shader_files > 0, #shader_files > 0 and (#shader_files .. " spv files") or "run xmake xrgui.gen_slang")

        status("generated icons", #icon_files > 0, #icon_files > 0 and (#icon_files .. " svg files") or "run xmake xrgui.gen_icon")

        if not ok then
            raise("XRGUI doctor found missing requirements")
        end
    end

    task("xrgui.doctor")
        on_run(run_xrgui_doctor)

        set_menu({
            usage = "check toolchain and generated assets for xrgui.quickstart"
        })
    task_end()

    task("xrgui.quickstart")
        on_run(function ()
            import("core.base.option")
            import("core.base.task")

            cprint("${bright}[xrgui.quickstart]${clear} configure MSVC debug build")
            task.run("config", {toolchain = "msvc", mode = "debug"})

            local shader_files = os.files(path.join(current_dir, "properties/assets/shader/spv/*.spv"))
            if #shader_files == 0 then
                cprint("${bright}[xrgui.quickstart]${clear} generate shaders")
                task.run("xrgui.gen_slang")
            end

            local icon_files = os.files(path.join(current_dir, "properties/assets_raw/gen/icons/**.svg"))
            if #icon_files == 0 then
                cprint("${bright}[xrgui.quickstart]${clear} generate icons")
                task.run("xrgui.gen_icon")
            end

            cprint("${bright}[xrgui.quickstart]${clear} run doctor")
            run_xrgui_doctor()
            cprint("${bright}[xrgui.quickstart]${clear} build xrgui.hello")
            task.run("build", {target = "xrgui.hello"})
            if option.get("no-run") then
                return
            end
            cprint("${bright}[xrgui.quickstart]${clear} run xrgui.hello")
            os.execv("xmake", {"run", "xrgui.hello"})
        end)

        set_menu({
            usage = "configure, prepare assets, build, and run xrgui.hello",
            options = {
                {nil, "no-run", "k", nil, "Only prepare and build; do not launch the GUI"}
            }
        })
    task_end()
end

task("xrgui.gen_slang")
    on_run(function ()
        import("core.base.option")
        import("core.base.task")
        import("core.project.project")

        local user_config = option.get("config")
        local config_path = user_config == ""
            and path.join(current_dir, "properties/assets_raw/shader/config.toml")
            or path.absolute(user_config, os.curdir())
        task.run("build", {target = "shader_builder"})
        local builder = project.target("shader_builder")
        os.execv(path.absolute(builder:targetfile()), {config_path}, {curdir = path.directory(config_path)})
    end)

    set_menu({
        usage = "xmake xrgui.gen_slang [-f config.toml]",
        options = {
            {'f', "config", "kv", "", "Self-contained shader TOML (default: xrgui shaders)"},
        }
    })
task_end()

local cdb_normalizer = path.join(current_dir, "properties/tool/normalize_compile_commands.py")
local cdb_path = path.join(root_dir, "compile_commands.json")

-- Bind to the application's preferred target. The native generator opens its
-- output before collecting build commands and closes it only at the very end.
rule("xrgui.cdb")
    before_buildcmd(function (target)
        if target:data("plugin.project.kind") ~= "compile_commands" or not target:has_tool("cxx", "cl") then
            return
        end
        import("core.base.option")
        if option.taskname() ~= "project" or path.absolute(option.get("outputdir")) ~= root_dir then
            return
        end
        local preferred = path.absolute(target:autogendir())
        os.atexit(function (ok)
            if ok then
                os.execv("py", {cdb_normalizer, cdb_path, "--prefer-dir", preferred})
            end
        end)
    end)
rule_end()

task("xrgui.gen_cdb")
    on_run(function ()
        import("core.base.task")
        import("core.project.project")
        local staging = os.tmpfile()
        os.mkdir(staging)
        os.atexit(function () os.tryrm(staging) end)
        cprint("${bright}[xrgui.gen_cdb]${clear} export compile_commands.json")
        task.run("project", {kind = "compile_commands", outputdir = staging})
        local args = {cdb_normalizer, path.join(staging, "compile_commands.json"), "--output", cdb_path}
        for _, target in ipairs(project.ordertargets()) do
            if target:rule("xrgui.cdb") then
                table.join2(args, {"--prefer-dir", path.absolute(target:autogendir())})
                break
            end
        end
        os.execv("py", args, {curdir = root_dir})
    end)

    set_menu({
        usage = "generate a de-duplicated compile_commands.json",
        description = "export C++ module interfaces once and reject module-name collisions"
    })
task_end()

task("xrgui.gen_icon")
    on_run(function ()
        local builder = path.join(current_dir, "properties/assets_raw/svg_normalize.py")
        local input_dir = path.join(current_dir, "properties/assets_raw/icons")
        local output_dir = path.join(current_dir, "properties/assets_raw/gen/icons")

        os.execv("py", {builder, "-i", input_dir, "-o", output_dir})
    end)

    set_menu({
        usage = "generate path normalized icons for msdfgen"
    })
task_end()

task("xrgui.switch_mode")
    set_menu({
        usage = "xmake xrgui.switch_mode [mode]",
        description = "切换编译模式。若模式改变，则执行 clean 并重新生成 compile_commands",
        options = {
            {nil, "mode", "v", nil, "目标编译模式 (例如: debug, release)"}
        }
    })

    on_run(function ()
        import("core.project.config")
        import("core.base.option")
        import("core.base.task")

        local target_mode = option.get("mode")
        if not target_mode then
            cprint("${red}错误: 请指定目标模式！例如: xmake xrgui.switch_mode debug${clear}")
            return
        end

        config.load()
        local current_mode = config.get("mode")

        if current_mode == target_mode then
            cprint("${color.success}当前已经是 %s 模式，无需进行任何操作。${clear}", target_mode)
            return
        end

        cprint("${yellow}正在将模式从 '%s' 切换至 '%s'...${clear}", tostring(current_mode), target_mode)

        task.run("config", {mode = target_mode})
        task.run("clean")
        task.run("xrgui.gen_cdb")

        cprint("${color.success}模式切换与清理配置完成！${clear}")
    end)
task_end()
