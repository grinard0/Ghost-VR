-- RE7 VR Reloaded on the REFramework build this port ships (nightly 01433).
-- Reloaded was written for REFramework's pd-upscaler build, which gives every
-- pre-hook a new args table. 01433 takes the table from a pool and hands it to
-- the next hook as soon as the pre-hook returns, so a script that keeps args
-- for its post-hook (Reloaded's utility/RE7.lua does, for the camera and the
-- player movement) reads some other hook's arguments there. This gives every
-- pre-hook its own table again and copies what it changed back.
-- The tile puts this beside Reloaded only. It has to run before the scripts
-- that hook: autorun loads in name order (Wine lists folders sorted), hence
-- the 0 in the name.
if reframework:get_game_name() ~= "re7" then return end
if rawget(_G, "__ps5_own_hook_args") then return end
rawset(_G, "__ps5_own_hook_args", true)

-- The holsters read their settings again up to nine times a second, 60 KB from the disk and parsed, 2 ms each time in the
-- middle of a frame. A file that is read again and that no script has written since is handed out from memory: a copy of its
-- own for everyone who asks, as from the disk. json.ps5_peek is for who only reads it: the kept one itself, no copy made.
local function copy(v)
    if type(v) ~= "table" then return v end
    local t = {}
    for k, x in pairs(v) do t[k] = copy(x) end
    return t
end
if type(json) == "table" and type(json.load_file) == "function" and type(json.dump_file) == "function" then
    local load_file, dump_file, seen, held = json.load_file, json.dump_file, {}, {}
    json.load_file = function(path, ...)
        if held[path] ~= nil then return copy(held[path]) end
        local data = load_file(path, ...)
        if type(path) == "string" and type(data) == "table" then
            if seen[path] then held[path] = copy(data) end -- most are read once
            seen[path] = true
        end
        return data
    end
    json.ps5_peek = function(path)
        if held[path] == nil then
            local data = load_file(path)
            if type(data) ~= "table" then return data end
            held[path] = data
        end
        return held[path]
    end
    json.dump_file = function(path, ...)
        if path ~= nil then held[path] = nil end
        return dump_file(path, ...)
    end
end

-- Which of the mod's files a function is in ("re7_vr_reload"), or "".
local function file_of(fn)
    if type(fn) ~= "function" or type(debug) ~= "table" then return "" end
    return (debug.getinfo(fn, "S").source or ""):match("([%w_]+)%.lua") or ""
end

-- The table is copied for every hook of the mod, over 90 times a frame, so the copy is kept to one table and two passes.
local move = table.move
local function own_args(pre)
    if type(pre) ~= "function" then return pre end
    return function(args)
        local n = #args
        local own = move(args, 1, n, 1, {})
        local result = pre(own)
        for i = 1, n do
            local v = own[i]
            if v ~= args[i] then args[i] = v end
        end
        return result
    end
end

-- Reloaded's manual reload hooks the five calls that place a joint, for the whole game (65 a frame, standing still), and
-- has to say no to one joint only while loose ammo is in the left hand. The rest of the time its answer is always "go
-- on", so its question is asked first here and nothing else is looked up: the same answer, for a tenth of the time.
local JOINT = { ["via.Joint"] = true, ["via.motion.Joint"] = true }
local function joint_guard(method, pre)
    if file_of(pre) ~= "re7_vr_reload" then return nil end
    local ok, owner = pcall(function() return method:get_declaring_type():get_full_name() end)
    if not ok or not JOINT[owner] then return nil end
    for i = 1, 60 do
        local name, value = debug.getupvalue(pre, i)
        if name == nil then return nil end
        if name == "MR" and type(value) == "table" and type(value.ammo_drop) == "table" then
            local guard = own_args(pre)
            return function(args)
                local drop = value.ammo_drop
                if drop and (drop.state ~= "IN_HAND" or drop._pose_write == true) then return end
                return guard(args)
            end
        end
    end
    return nil
end

local hook = sdk.hook
sdk.hook = function(method, pre, post, ...)
    local guard = joint_guard(method, pre)
    if guard then return hook(method, guard, nil, ...) end -- its post-hook hands the value back as it is
    return hook(method, own_args(pre), post, ...)
end

if sdk.hook_vtable then
    local hook_vtable = sdk.hook_vtable
    sdk.hook_vtable = function(obj, method, pre, post, ...)
        return hook_vtable(obj, method, own_args(pre), post, ...)
    end
end

-- REFramework draws the two eyes one after the other and calls on_frame for each. These look at the hands, the holsters
-- and what is in reach, which is the same for both, and draw nothing: once a frame of the game is enough (about 2 ms of
-- a console's frame). A picture's own scripts (the ammo display, the menus) stay as they are.
local ONCE = { re7_vr_holster = true, re7_vr_holster_visuals = true, re7_vr_physical_grab = true, re7_vr_inspect_grab = true, re7_psvr2_triggers = true }
local game_frame = 0
re.on_pre_application_entry("UpdateHID", function()
    game_frame = game_frame + 1
    rawset(_G, "__ps5_frame", game_frame) -- for what the mod's own files keep for a frame
end)
local on_frame = re.on_frame
re.on_frame = function(fn, ...)
    if not ONCE[file_of(fn)] then return on_frame(fn, ...) end
    local done = -1
    return on_frame(function()
        if done == game_frame then return end
        done = game_frame
        return fn()
    end, ...)
end

-- Reloaded's haptics put a table in the place of REFramework's vrmod that made a new function for every single call
-- through it (every pose and button a script asks for). The functions are kept now.
on_frame(function()
    local proxy = rawget(_G, "vrmod")
    if type(proxy) ~= "table" then return end
    local meta = getmetatable(proxy)
    if type(meta) ~= "table" or type(meta.__index) ~= "function" or rawget(meta, "__ps5_kept") then return end
    local look, kept = meta.__index, {}
    meta.__ps5_kept = kept
    meta.__index = function(t, key)
        local v = kept[key]
        if v ~= nil then return v end
        v = look(t, key)
        if type(v) == "function" then kept[key] = v end
        return v
    end
end)

log.info("[ps5vr] Reloaded compat: own args table per pre-hook, hands and holsters once a frame, settings files read once")

-- Reloaded's adaptive triggers on the Sense controllers. Its re7_psvr2_triggers.lua
-- picks a profile for the weapon in hand every frame and hands it to its plugin,
-- which drives a bridge program for the PC's PSVR2 Toolkit (both left out here).
-- This is that plugin for the PS5: the bridge's effects (v0.6), sent through
-- REFramework's haptics with a negative frequency, which PS5XR takes as a Sense
-- trigger command: -1MABCD, libScePad's mode M and its bytes A-D.
if rawget(_G, "re7_psvr2_native") == nil then
    -- profile: { mode, a, b, c } as the bridge sends them (1 feedback, 2 weapon)
    local effects = {
        [1] = { 1, 4, 1, 0 }, -- test: pushes back from 4, strength 1
        [2] = { 2, 2, 3, 3 }, -- handguns: gives way between 2 and 3, strength 3
        [3] = { 2, 2, 3, 4 }, -- shotguns
        [4] = { 2, 2, 3, 4 }, -- magnum
        [5] = { 2, 2, 3, 3 }, -- machine gun
        [6] = { 1, 4, 2, 0 }, -- burner: pushes back from 4, strength 2
        [7] = { 2, 2, 8, 4 }, -- grenade launcher: 2 to 8, strength 4
    }
    local OFF = 100000
    local sent, sent_at = {}, {}
    local test_until, test_hand = 0, 1

    local function now_ms() return os.clock() * 1000.0 end

    local function code_for(profile)
        local e = effects[profile]
        if e == nil then return OFF end
        return OFF + e[1] * 10000 + e[2] * 1000 + e[3] * 100 + e[4] * 10
    end

    -- Again after a second as well, in case REFramework dropped it (controllers
    -- not up yet); PS5XR leaves a trigger alone when nothing changed.
    local function send(hand, code)
        local t = now_ms()
        if sent[hand] == code and t - (sent_at[hand] or 0) < 1000.0 then return end
        sent[hand], sent_at[hand] = code, t
        pcall(function()
            local vr = rawget(_G, "__re7_real_vrmod") or vrmod
            local source = hand == 0 and vr:get_left_joystick() or vr:get_right_joystick()
            vr:trigger_haptic_vibration(0.0, 0.0, -code, 0.0, source)
        end)
    end

    local native = {}
    -- profile 0 (or none): both triggers free; hand 0 left, 1 right.
    function native.submit(profile, hand)
        if now_ms() < test_until then profile, hand = 1, test_hand end
        hand = hand == 0 and 0 or 1
        send(hand, code_for(profile))
        send(1 - hand, OFF)
    end
    function native.off()
        test_until = 0
        send(0, OFF)
        send(1, OFF)
    end
    function native.disconnect() native.off() end
    function native.test(hand)
        test_hand, test_until = hand == 0 and 0 or 1, now_ms() + 2000.0
        return true
    end
    function native.connect() return true end
    function native.status() return 2 end -- "Ready"
    function native.result() return 0 end
    function native.running() return true end
    function native.milliseconds() return now_ms() end
    function native.poll_hotkey() return 0 end
    function native.gate_status() return "Original game firing input (PS5 Sense controllers)" end
    function native.write_status(text) end
    rawset(_G, "re7_psvr2_native", native)
    log.info("[ps5vr] Reloaded adaptive triggers: Sense controllers through PS5XR")
end
