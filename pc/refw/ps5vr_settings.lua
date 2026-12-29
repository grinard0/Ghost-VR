-- PS VR2 on PS5: render settings the headset needs, whatever the game's menu says.
-- RE Engine draws foliage, hair, shadows and ray-traced AO with a dither pattern
-- that only TAA smooths out; without it the headset shows a crawling grain of
-- bright dots, sharpened further by FidelityFX. REFramework keeps a TAA history
-- per eye (its temporal fix), so TAA is kept on (the tile also sets REFramework's
-- "Force Disable TAA" off). Film grain, chromatic aberration and depth of field
-- are flat-screen camera effects: in the lenses they read as noise and blur, the
-- way REFramework already treats motion blur, lens distortion and lens flares.
-- Everything else stays as the player set it in the game. From 0.9.11 to 1.4.16 this
-- script also put every quality setting at its highest and FidelityFX off, again every
-- 2 seconds: shadows and meshes a player had at their lowest went back to the highest
-- (RE2 739: 34 fps with memory free, 23 after it ran out), and RE7 ran the console's
-- 12 GB out. No setting that costs memory or speed belongs in here.
local renderer_t = sdk.find_type_definition("via.render.Renderer")
local next_check = 0
local logged = false

-- AntiAliasingType: FXAA 0, TAA 1, FXAA_TAA 2, SMAA 3, NONE 4
local wanted = {
    { "FilmGrainEnable", false },
    { "ChromaticAberration", false },
    { "DepthOfFiledEnable", false },
}

re.on_frame(function()
    local now = os.clock()
    if now < next_check then return end
    next_check = now + 2.0
    local renderer = sdk.get_native_singleton("via.render.Renderer")
    if renderer == nil then return end
    local config = sdk.call_native_func(renderer, renderer_t, "get_RenderConfig")
    if config == nil then return end
    local changed = {}
    local ok, aa = pcall(function() return config:call("get_AntiAliasing") end)
    if ok and aa ~= 1 and aa ~= 2 then
        pcall(function() config:call("set_AntiAliasing", 1) end)
        changed[#changed + 1] = "AntiAliasing " .. tostring(aa) .. " -> TAA"
    end
    for _, w in ipairs(wanted) do
        local got, v = pcall(function() return config:call("get_" .. w[1]) end)
        if got and v ~= w[2] then
            pcall(function() config:call("set_" .. w[1], w[2]) end)
            changed[#changed + 1] = w[1] .. " -> " .. tostring(w[2])
        end
    end
    if #changed > 0 then
        log.info("[ps5vr] " .. table.concat(changed, ", "))
    elseif not logged then
        log.info("[ps5vr] render settings as the headset needs them")
    end
    logged = true
end)

-- What the game itself has of the gamepad. PS5XR's log says what the game was given ("pad: the game's gamepad in 10 s"),
-- not whether it took it: Devil May Cry 5 (571 to 742) looked for a DirectInput controller first, found none on the older
-- Wine and never read XInput, while every button was there. At the start, then every 10 s while it changes:
--   [ps5vr] pad: the game's own gamepad: via.hid.GamePadDevice, Connecting=true; buttons 0x40, sticks up to 1.00 and 0.00
--   [ps5vr] pad: the game's own gamepad: none
local pad_t = sdk.find_type_definition("via.hid.GamePad")
local pad = { from = nil, lines = 0, buttons = 0, far = { 0, 0 }, name = "none", said = nil, getters = {} }

-- The device's own yes/no getters about being connected, whatever this build of the engine calls them.
local function connect_getters(t)
    local out = {}
    for _, m in ipairs(t:get_methods()) do
        local name = m:get_name()
        if name:sub(1, 4) == "get_" and name:find("Connect") and m:get_num_params() == 0 then out[#out + 1] = name end
    end
    return out
end

local function pad_read()
    local system = sdk.get_native_singleton("via.hid.GamePad")
    if system == nil then return end
    local merged = pad_t:get_method("get_MergedDevice") ~= nil and sdk.call_native_func(system, pad_t, "get_MergedDevice") or nil
    local device = merged or sdk.call_native_func(system, pad_t, "get_LastInputDevice")
    if device == nil then
        pad.name = "none"
        return
    end
    local t = device:get_type_definition()
    local kind = t:get_full_name()
    if pad.getters[kind] == nil then pad.getters[kind] = connect_getters(t) end
    local said = { kind }
    for _, name in ipairs(pad.getters[kind]) do said[#said + 1] = name:sub(5) .. "=" .. tostring(device:call(name)) end
    pad.name = table.concat(said, ", ")
    pad.buttons = pad.buttons | (math.tointeger(device:call("get_Button")) or 0)
    for i, name in ipairs({ "get_AxisL", "get_AxisR" }) do
        local axis = device:call(name)
        if axis ~= nil then pad.far[i] = math.max(pad.far[i], math.abs(axis.x), math.abs(axis.y)) end
    end
end

re.on_frame(function()
    if pad_t == nil or pad.lines >= 60 then return end
    local ok, why = pcall(pad_read)
    if not ok then pad.name = "not read: " .. tostring(why) end
    local now = os.clock()
    if pad.from == nil then pad.from = now - 5.0 end -- the first line after 5 s
    if now - pad.from < 10.0 then return end
    local text = pad.name
    if pad.buttons ~= 0 or pad.far[1] > 0.3 or pad.far[2] > 0.3 then
        text = text .. string.format("; buttons 0x%x, sticks up to %.2f and %.2f", pad.buttons, pad.far[1], pad.far[2])
    end
    if text ~= pad.said then
        log.info("[ps5vr] pad: the game's own gamepad: " .. text)
        pad.said, pad.lines = text, pad.lines + 1
    end
    pad.from, pad.buttons, pad.far = now, 0, { 0, 0 }
end)

-- RESIDENT EVIL 7 asks for a server at its start ("Connecting to the network. Please wait") and sends Capcom's RE.NET its
-- results when a chapter's data loads. Ghost VR plays offline, so both failed, and the second one's "Network connection
-- has been lost" stood in the middle of the picture, where no Sense button closes it (Discord 12-27, seen on the
-- console 12-28). The game never asks now, no web request of its goes out, and the engine keeps its message to itself.
-- This game only: others have online play, and their messages are for the player.
if reframework:get_game_name() ~= "re7" then return end
local blocked, silent = {}, nil

local function never(type_name, names, result)
    local t = sdk.find_type_definition(type_name)
    if t == nil then return end
    for _, method in ipairs(t:get_methods()) do
        local name = method:get_name()
        if names[name] then
            sdk.hook(method, function()
                if not blocked[name] then log.info("[ps5vr] offline: " .. type_name .. "." .. name .. " left out") end
                blocked[name] = (blocked[name] or 0) + 1
                return sdk.PreHookResult.SKIP_ORIGINAL
            end, function(ret)
                if result ~= nil then return sdk.to_ptr(result) end
                return ret
            end)
        end
    end
end
never("app.GameManager", { requestReNetSendResult = true, requestReNetGetNowOnSale = true, CH8requestReNetSendResult = true })
never("via.network.HttpClient", { request = true }, 0)

local core = sdk.find_type_definition("via.network.Core")
local get_silent = core and core:get_method("get_DisuseShowError")
local set_silent = core and core:get_method("set_DisuseShowError")
local function hush() -- the engine starts its network after the scripts, and that puts the message back on
    if get_silent == nil or set_silent == nil then return end
    pcall(function()
        if not get_silent:call(nil) then
            set_silent:call(nil, true)
            if not silent then log.info("[ps5vr] offline: no network messages") end
            silent = true
        end
    end)
end
hush()
local next_hush = 0
re.on_frame(function()
    local now = os.clock()
    if now < next_hush then return end
    next_hush = now + 0.5
    hush()
end)
