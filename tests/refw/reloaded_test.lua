-- pc/games/re7/reloaded/files/.../0ps5_reloaded_compat.lua on a stand-in for REFramework, with the mod's own code where it
-- matters:   lua tests/refw/reloaded_test.lua [the script]
-- It makes RE7 VR Reloaded cheaper on the console (12-28: the scripts took 7.5 ms of a 32 ms frame), and none of its
-- answers may change: arguments kept for the post-hook, the joint guard, haptics through vrmod's stand-in.
local script = arg[1] or "pc/games/re7/reloaded/files/reframework/autorun/0ps5_reloaded_compat.lua"
local MOD = "pc/games/re7/reloaded/mod/reframework/autorun/"
local failed = 0
local function expect(what, ok)
    print((ok and "ok   " or "FAIL ") .. what)
    if not ok then failed = failed + 1 end
end

-- REFramework: one args table for all hooks (its pool hands the last one out again), callbacks in order, on_frame per eye
local pool, hooks, pre_entry, frames, looked = {}, {}, {}, {}, 0
local G
local function method(owner, name)
    return { get_name = function() return name end, key = owner .. "." .. name,
        get_declaring_type = function() return { get_full_name = function() return owner end } end }
end
G = setmetatable({
    sdk = { PreHookResult = { CALL_ORIGINAL = 0, SKIP_ORIGINAL = 1 },
        hook = function(m, pre, post) hooks[m.key] = hooks[m.key] or {}; table.insert(hooks[m.key], { pre, post }) end,
        find_type_definition = function(owner) return { get_method = function(_, n) return method(owner, n) end } end,
        to_managed_object = function(o) looked = looked + 1; return o end,
        is_valid_obj = function() return true end },
    re = { on_frame = function(f) frames[#frames + 1] = f end,
        on_pre_application_entry = function(n, f) pre_entry[n] = pre_entry[n] or {}; table.insert(pre_entry[n], f) end },
    reframework = { get_game_name = function() return "re7" end },
    log = { info = function() end }, vrmod = nil,
}, { __index = _G })
G._G = G
G.rawget, G.rawset = rawget, rawset
local disk, reads = { ["a.json"] = { hip = { x = 1, off = false }, list = { 1, 2 } } }, 0
local function deep(v) if type(v) ~= "table" then return v end local t = {} for k, x in pairs(v) do t[k] = deep(x) end return t end
G.json = { load_file = function(p) reads = reads + 1; return deep(disk[p]) end, dump_file = function(p, d) disk[p] = deep(d); return true end }
assert(loadfile(script, "t", G))()
do -- a settings file that is polled comes from the disk twice, then only after someone wrote it
    local same, last = true, nil
    for i = 1, 50 do
        local d = G.json.load_file("a.json")
        same = same and d ~= last and d.hip.x == 1 and d.hip.off == false and #d.list == 2
        d.hip.x, d.list[3], last = 9, 3, d -- what a reader does to its copy stays its own
    end
    expect("a polled settings file: the same every time, read twice", same and reads == 2)
    expect("written: the next read has the new one", G.json.dump_file("a.json", { hip = { x = 5 } }) == true and G.json.load_file("a.json").hip.x == 5 and reads == 3)
    local shared = G.json.ps5_peek("a.json")
    expect("who only reads gets the kept one, no copy", shared.hip.x == 5 and G.json.ps5_peek("a.json") == shared and G.json.load_file("a.json") ~= shared and reads <= 4)
    G.json.dump_file("a.json", { hip = { x = 6 } })
    expect("and the new one after a write", G.json.ps5_peek("a.json").hip.x == 6 and G.json.ps5_peek("c.json") == nil)
    reads = 3
    expect("a file that isn't there is asked for every time", G.json.load_file("b.json") == nil and G.json.load_file("b.json") == nil and reads == 5)
end

-- the engine calls a method: true when the hooks let it run, and what it was called with
local function call(key, ...)
    local list, args = hooks[key] or {}, { ... }
    local go = true
    for _, h in ipairs(list) do
        for i, v in ipairs(args) do pool[i] = v end
        if h[1] and h[1](pool) == 1 then go = false end
        for i in ipairs(args) do args[i] = pool[i] end
    end
    for i = 1, #args do pool[i] = "another hook's" end
    for _, h in ipairs(list) do if h[2] then h[2]("ret") end end
    return go, args
end
local function game_frame() for _, f in ipairs(pre_entry.UpdateHID or {}) do f() end for _ = 1, 2 do for _, f in ipairs(frames) do f() end end end

-- utility/RE7.lua keeps the arguments of the camera and the movement for its post-hook
local seen
load([[local kept
sdk.hook(sdk.find_type_definition("app.PlayerMovement"):get_method("doLateUpdate"), function(args) kept = args end,
    function(ret) seen(kept[2]) return ret end)]], "@reframework/autorun/utility/RE7.lua", "t",
    setmetatable({ seen = function(v) seen = v end }, { __index = G }))()
call("app.PlayerMovement.doLateUpdate", "thread", "movement", 3)
expect("a hook that keeps its arguments has its own in the post-hook", seen == "movement")
load([[sdk.hook(sdk.find_type_definition("app.X"):get_method("f"), function(args) args[3] = args[3] * 2 end)]], "@x.lua", "t", G)()
local _, args = call("app.X.f", "thread", "this", 21)
expect("an argument a hook changes reaches the game, the others stay", args[3] == 42 and args[2] == "this")

-- the joint guard, as the mod has it
local text = assert(io.open(MOD .. "re7_vr_reload.lua", "rb")):read("a"):gsub("\r", "")
local function cut(from, to) local a = assert(text:find(from, 1, true), from); local b = assert(text:find(to, a, true)); return text:sub(a, b + #to - 1) end
local held = { get_address = function() return 77 end, get_type_definition = function() return {} end }
local other = { get_address = function() return 78 end, get_type_definition = function() return {} end }
local MR = { generation = 4, ammo_drop = { state = "IDLE", joint = held } }
load("local MR, log_info = ...\n" .. cut("local managed_alive\n", "\n    end\nend\n") .. cut("local JOINT_GUARD_METHODS", "\n}\n")
    .. cut("local function ammo_drop_joint_is_held_target", "\nend\n") .. cut("local function install_ammo_joint_guard_hooks", "\nend\n")
    .. "return install_ammo_joint_guard_hooks()", "@reframework/autorun/re7_vr_reload.lua", "t", G)(MR, function() end)
looked = 0
for _ = 1, 40 do call("via.Joint.set_Rotation", "thread", held, 1) end
expect("no ammo in the hand: every joint goes on, nothing looked up", call("via.Joint.set_Position", "thread", held, 1) and looked == 0)
MR.ammo_drop.state = "IN_HAND"
expect("ammo in the hand: the game may not move its joint", not call("via.Joint.set_Rotation", "thread", held, 1))
expect("but any other", call("via.Joint.set_Rotation", "thread", other, 1))
MR.ammo_drop._pose_write = true
expect("and the mod itself may", call("via.Joint.set_LocalPosition", "thread", held, 1))
MR.ammo_drop = { state = "IN_HAND", joint = other }
expect("a new ammo_drop table counts", not call("via.motion.Joint.set_Position", "thread", other, 1))
MR.generation = 5
expect("a script that was loaded again leaves it alone", call("via.Joint.set_Rotation", "thread", other, 1))

-- on_frame: the hands' scripts once a game frame, what draws for both eyes
local n = {}
for _, f in ipairs({ "re7_vr_holster", "re7_vr_physical_grab", "re7_vr_inspect_grab", "re7_psvr2_triggers", "re7_vr_reload", "re7_vr_ammo_hud", "re8_vr" }) do
    load("local n = ... re.on_frame(function() n[" .. ("%q"):format(f) .. "] = (n[" .. ("%q"):format(f) .. "] or 0) + 1 end)", "@reframework/autorun/" .. f .. ".lua", "t", G)(n)
end
for _ = 1, 10 do game_frame() end
expect("holsters, grabbing, looking and the triggers run once a frame", n.re7_vr_holster == 10 and n.re7_vr_physical_grab == 10
    and n.re7_vr_inspect_grab == 10 and n.re7_psvr2_triggers == 10)
expect("the reload (it measures the pictures' beat) and what draws run for both eyes", n.re7_vr_reload == 20 and n.re7_vr_ammo_hud == 20 and n.re8_vr == 20)
for _, f in ipairs({ "re7_vr_holster", "re7_vr_physical_grab", "re7_vr_inspect_grab", "re7_psvr2_triggers" }) do
    local src = assert(io.open(MOD .. f .. ".lua", "rb")):read("a"):gsub("\r", "")
    local draws = false
    for body in src:gmatch("re%.on_frame(%b())") do draws = draws or body:find("imgui%.") or body:find("draw%.") end
    expect(f .. "'s on_frame draws nothing in the mod's version here", not draws)
end

-- vrmod's stand-in, as re7_vr_haptics.lua makes it: a new function for each look until now
local real, made = { hits = 0 }, 0
function real:is_using_controllers() self.hits = self.hits + 1 return true end
function real:add(a, b) return a + b, self end
G.vrmod = setmetatable({}, { __index = function(_, key)
    if key == "trigger_haptic_vibration" then return "ours" end
    local v = real[key]
    if type(v) == "function" then made = made + 1; return function(_, ...) return v(real, ...) end end
    return v
end })
game_frame()
for _ = 1, 50 do G.vrmod:is_using_controllers() end
expect("vrmod's functions are made once (" .. made .. ")", made == 1 and real.hits == 50)
local sum, who = G.vrmod:add(2, 3)
real.level = 7
expect("and give the same answers", sum == 5 and who == real and G.vrmod.trigger_haptic_vibration == "ours" and G.vrmod.level == 7)
real.level = 8
expect("a value is read every time", G.vrmod.level == 8)

print(failed == 0 and "reloaded script: all passed" or ("reloaded script: " .. failed .. " failed"))
os.exit(failed == 0 and 0 or 1)
