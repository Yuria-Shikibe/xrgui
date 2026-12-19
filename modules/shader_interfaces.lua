-- Register generated files before xmake constructs its module-scanner job graph.
-- Only shader names are needed here; the host tool validates the complete TOML.
-- Filenames retain output stems, so C++ identifier normalization is not duplicated.
import("core.base.json")

local function name_value(text, config)
    local quote = text:sub(1, 1)
    assert(quote == '"' or quote == "'", "shader name must be a quoted single-line string in %s", config)
    local escaped = false
    for i = 2, #text do
        local c = text:sub(i, i)
        if not escaped and c == quote then
            local tail = text:sub(i + 1):trim()
            assert(tail == "" or tail:sub(1, 1) == "#", "invalid shader name in %s", config)
            if quote == "'" then return text:sub(2, i - 1) end
            return json.decode(text:sub(1, i))
        end
        if quote == '"' and not escaped and c == "\\" then escaped = true else escaped = false end
    end
    raise("unterminated shader name in %s", config)
end

function add(target, config, module_file)
    local shader = false
    local count, named = 0, 0
    local directory = path.join(path.directory(module_file), path.basename(module_file))
    for line in io.lines(config) do
        if line:match("^%s*%[%[shaders%]%]") then
            shader = true
            count = count + 1
        elseif line:match("^%s*%[") then
            shader = false
        elseif shader then
            local value = line:match("^%s*name%s*=%s*(.*)$")
            if value then
                local name = name_value(value, config)
                assert(#name > 0 and not name:find('[/\\:<>"|?*\r\n]') and not name:match("[%. ]$"),
                    "invalid shader output stem in %s", config)
                target:add("files", path.join(directory, name .. ".ixx"), {public = true, always_added = true})
                named = named + 1
            end
        end
    end
    assert(count > 0 and count == named, "each [[shaders]] entry needs a single-line name in %s", config)
end
