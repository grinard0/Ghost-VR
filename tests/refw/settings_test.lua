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
    local sets, lines, frames, clock = {}, {}, {}, 0 -- the script has more than one on_frame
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
        re = { on_frame = function(f) frames[#frames + 1] = f end },
        reframework = { get_game_name = function() return "re2" end },
        log = { info = function(text) -- the gamepad's lines have a test of their own (test_ps5vr_settings.lua)
            if not text:find("[ps5vr] pad:", 1, true) then lines[#lines + 1] = text end
        end },
        os = { clock = function() return clock end },
    }, { __index = _G })
    assert(loadfile(script, "t", env))()
    for s = 0, seconds * 60 do
        clock = s / 60
        if during and s == 60 * 5 then during(settings) end
        for _, frame in ipairs(frames) do frame() end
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

-- RESIDENT EVIL 7 offline (12-28): what asks a server is left out and the engine's own message is off, whenever its network
-- starts. Any other game keeps its online play and its messages.
local function offline(game, types)
    local calls, hooks, frames, clock, show = {}, {}, {}, 0, false
    local function method(type_name, name)
        return { get_name = function() return name end, key = type_name .. "." .. name,
            call = function(_, _, v) if name:sub(1, 4) == "get_" then return show end show = v end }
    end
    local env = setmetatable({
        sdk = { PreHookResult = { CALL_ORIGINAL = 0, SKIP_ORIGINAL = 1 }, to_ptr = function(v) return { ptr = v } end,
            find_type_definition = function(name)
                local names = types[name]
                if names == nil then return nil end
                local list = {}
                for i, n in ipairs(names) do list[i] = method(name, n) end
                return { get_methods = function() return list end,
                    get_method = function(_, n) for _, m in ipairs(list) do if m:get_name() == n then return m end end end }
            end,
            get_native_singleton = function() return nil end,
            hook = function(m, pre, post) hooks[m.key] = { pre, post } end },
        re = { on_frame = function(f) frames[#frames + 1] = f end },
        reframework = { get_game_name = function() return game end },
        log = { info = function() end },
        os = { clock = function() return clock end },
    }, { __index = _G })
    assert(loadfile(script, "t", env))()
    return {
        call = function(key) -- the engine calls it
            local h = hooks[key]
            if h and h[1]({}) == 1 then return h[2] and h[2]("nothing") end
            calls[#calls + 1] = key
            return "answered"
        end,
        seconds = function(s) for _ = 1, s * 60 do clock = clock + 1 / 60; for _, f in ipairs(frames) do f() end end end,
        engine_network_starts = function() show = false end,
        silent = function() return show end, calls = calls,
    }
end
local RE7 = { ["app.GameManager"] = { "update", "requestReNetSendResult", "requestReNetGetNowOnSale", "CH8requestReNetSendResult" },
    ["via.network.HttpClient"] = { "request", "update" }, ["via.network.Core"] = { "get_DisuseShowError", "set_DisuseShowError" } }
local g = offline("re7", RE7)
expect("re7: the engine's network message is off from the start", g.silent())
g.engine_network_starts()
g.seconds(1)
expect("re7: and again when the engine starts its network later", g.silent())
for _, k in ipairs({ "app.GameManager.requestReNetSendResult", "app.GameManager.requestReNetGetNowOnSale",
    "app.GameManager.CH8requestReNetSendResult", "via.network.HttpClient.request" }) do g.call(k) end
expect("re7: nothing asks a server (" .. #g.calls .. ")", #g.calls == 0)
expect("re7: a web request comes back as error 0", g.call("via.network.HttpClient.request").ptr == 0)
g.call("app.GameManager.update")
expect("re7: the rest of the game manager runs", #g.calls == 1)
g = offline("re3", RE7)
g.seconds(1)
g.call("via.network.HttpClient.request")
expect("another game keeps its requests and its messages", #g.calls == 1 and not g.silent())
expect("an RE7 without these types starts", pcall(offline, "re7", {}))

print(failed == 0 and "settings script: all passed" or ("settings script: " .. failed .. " failed"))
os.exit(failed == 0 and 0 or 1)
