-- pc/refw/ps5vr_settings.lua, the script itself, on a stand-in for REFramework's API and RE Engine's RenderConfig:
--   lua tests/refw/settings_test.lua [pc/refw/ps5vr_settings.lua]
-- The enums and names are RE7's (research/06 7c, re7_config.ini in report 449). What it must do: TAA on, film grain,
-- chromatic aberration and depth of field off. What it must never do: touch a setting that costs memory or speed.
local script = arg[1] or "pc/refw/ps5vr_settings.lua"
local failed = 0
local function expect(what, ok)
    print((ok and "ok   " or "FAIL ") .. what)
    if not ok then failed = failed + 1 end
end

local QUALITY = { LOWEST = 0, LOW = 1, STANDARD = 2, HIGH = 3, HIGHEST = 4, NONE = 5 }
local UPSCALE = { None = 0, UltraQuality = 1, Quality = 2, Balanced = 3, Performance = 4 }
local AA = { FXAA = 0, TAA = 1, FXAA_TAA = 2, SMAA = 3, NONE = 4 }
local ENUMS = { ShadowQuality = QUALITY, MeshQuality = QUALITY, TextureQuality = QUALITY, TransparentBufferQuality = QUALITY,
    RayTracingQuality = QUALITY, RayTracingSpecularRoughnessThresholdQuality = QUALITY, UpscaleType = UPSCALE, AntiAliasing = AA }

local function enum_type(values)
    local t = {}
    function t:is_a(name) return name == "System.Enum" end
    function t:get_field(name)
        if values[name] == nil then return nil end
        return { is_static = function() return true end, get_data = function() return values[name] end }
    end
    return t
end

-- One game with these settings; run() plays the script for some seconds and returns the config, the sets and the log.
local function run(settings, seconds, during)
    local sets, lines, frame, clock = {}, {}, nil, 0
    local config = {}
    function config:call(name, value)
        local key = name:sub(5)
        if settings[key] == nil then error("no such method " .. name) end
        if name:sub(1, 4) == "get_" then return settings[key] end
        sets[#sets + 1] = key
        settings[key] = value
    end
    function config:get_type_definition()
        local methods = {}
        for key in pairs(settings) do
            local e = ENUMS[key]
            methods[#methods + 1] = { get_name = function() return "set_" .. key end, get_num_params = function() return 1 end,
                get_param_types = function() return { e and enum_type(e) or { is_a = function() return false end } } end }
        end
        return { get_methods = function() return methods end }
    end
    local env = setmetatable({
        sdk = { find_type_definition = function() return {} end, get_native_singleton = function() return {} end,
            call_native_func = function() return config end },
        re = { on_frame = function(f) frame = f end },
        log = { info = function(text) lines[#lines + 1] = text end },
        os = { clock = function() return clock end },
    }, { __index = _G })
    assert(loadfile(script, "t", env))()
    for s = 0, seconds * 60 do
        clock = s / 60
        if during and s == 60 * 5 then during(settings) end
        frame()
    end
    return settings, sets, lines
end

-- RE2 739's player: everything low, FidelityFX on Performance (the script put it all back to the highest)
local low = { ShadowQuality = 0, MeshQuality = 0, TextureQuality = 1, TransparentBufferQuality = 1, RayTracingQuality = 1,
    RayTracingSpecularRoughnessThresholdQuality = 1, UpscaleType = 4, ImageQualityRate = 0.8, AntiAliasing = 4,
    FilmGrainEnable = true, ChromaticAberration = true, DepthOfFiledEnable = true }
local want = {}
for k, v in pairs(low) do want[k] = v end
want.AntiAliasing, want.FilmGrainEnable, want.ChromaticAberration, want.DepthOfFiledEnable = 1, false, false, false
local got, sets, lines = run(low, 20)
for _, k in ipairs({ "ShadowQuality", "MeshQuality", "TextureQuality", "TransparentBufferQuality", "RayTracingQuality",
    "RayTracingSpecularRoughnessThresholdQuality", "UpscaleType", "ImageQualityRate" }) do
    expect(k .. " stays as the player set it", got[k] == want[k])
end
expect("no anti-aliasing becomes TAA", got.AntiAliasing == 1)
expect("film grain, chromatic aberration and depth of field are off", not got.FilmGrainEnable and not got.ChromaticAberration
    and not got.DepthOfFiledEnable)
expect("4 settings set, once each in 20 s (" .. #sets .. ")", #sets == 4)
expect("the log says what changed", #lines == 1 and lines[1]:find("AntiAliasing 4 -> TAA", 1, true) ~= nil)

-- RE7's own choice on a first start (449's re7_config.ini): FXAA+TAA stays, so do ray tracing low and FidelityFX
got, sets = run({ ShadowQuality = 4, MeshQuality = 4, TextureQuality = 4, TransparentBufferQuality = 3, RayTracingQuality = 1,
    UpscaleType = 1, ImageQualityRate = 1, AntiAliasing = 2, FilmGrainEnable = false, ChromaticAberration = false,
    DepthOfFiledEnable = false }, 10)
expect("RE7's defaults: nothing touched", #sets == 0 and got.RayTracingQuality == 1 and got.UpscaleType == 1 and got.AntiAliasing == 2)

-- turned down in the game's menu while it runs ("19 fps no matter what settings you change", Discord 12-27)
got = run({ ShadowQuality = 4, TextureQuality = 4, RayTracingQuality = 4, UpscaleType = 0, AntiAliasing = 1 }, 20,
    function(s) s.ShadowQuality, s.TextureQuality, s.RayTracingQuality, s.UpscaleType, s.AntiAliasing = 1, 1, 0, 3, 3 end)
expect("a change in the game's menu holds", got.ShadowQuality == 1 and got.TextureQuality == 1 and got.RayTracingQuality == 0
    and got.UpscaleType == 3)
expect("but TAA comes back", got.AntiAliasing == 1)
-- a game without some of them (RE Engine versions differ): no error out of on_frame
expect("a game with none of these settings runs on", pcall(run, { ShadowQuality = 2 }, 5))

print(failed == 0 and "settings script: all passed" or ("settings script: " .. failed .. " failed"))
os.exit(failed == 0 and 0 or 1)
