-- RE7 VR Reloaded with Ghost VR's one-frame memory: what is on the player and where its joints are is looked up once a
-- frame of the game. The answers stay the script's own:   lua tests/refw/frame_test.lua
local MOD = "pc/games/re7/reloaded/mod/reframework/autorun/"
local failed = 0
local function expect(what, ok) print((ok and "ok   " or "FAIL ") .. what); if not ok then failed = failed + 1 end end
local function read(name) local f = assert(io.open(MOD .. name, "rb")); local s = f:read("a"):gsub("\r\n", "\n"); f:close(); return s end
local function cut(text, from, to) local a = assert(text:find(from, 1, true), from); local _, b = text:find(to, a, true); return text:sub(a, assert(b, to)) end

-- a game: objects that can go, a player with parts, transforms with joints; every search is counted
local searches, on_hid = 0, {}
local function object(name, more) local o = more or {}; o.name, o.alive = name, true
    o.get_address = function(s) return s.alive and 77 or 0 end
    o.get_type_definition = function() return {} end
    return o end
local function transform(name, joints) local t = object(name); t.joints = joints
    t.call = function(s, m, a)
        if m == "getJointByName" then searches = searches + 1; return s.joints[a] end
        if m == "get_Position" then return { x = 1, y = 2, z = 3 } end
    end
    t.find = function(_, td) searches = searches + 1; return nil end
    return t end
local function joint(name) local j = object(name); j.call = function(_, m) if m == "get_Position" then return { x = 4, y = 5, z = 6 } end end; return j end
local function player(name) local p = object(name); p.parts = {}; p.tf = transform(name .. " tf", { Waist = joint("Waist"), Chest = joint("Chest") })
    p.call = function(s, m, td)
        if m == "getComponent(System.Type)" then searches = searches + 1; return s.parts[td] end
        if m == "get_Transform" then return s.tf end
    end
    return p end
local re8vr = { player = player("Ethan"), status = {} }
local G = setmetatable({
    sdk = { is_valid_obj = function(o) return o.alive end, typeof = function(n) return n end, get_managed_singleton = function() end,
        find_type_definition = function(n) return { get_runtime_type = function() return n end } end },
    re = { on_pre_application_entry = function(_, f) on_hid[#on_hid + 1] = f end }, re8vr = re8vr,
    MR = {}, HJ = {}, COMPONENTS = { last_scan = 0 },
    get_player_transform = function() return re8vr.player and re8vr.player.tf end,
}, { __index = _G })
G._G = G
local function frame() for _, f in ipairs(on_hid) do f() end end

-- the holsters
local text = read("re7_vr_holster.lua")
local H = load("local GameObject = { get_component = function(o, t) return o:call('getComponent(System.Type)', t) end }\n"
    .. cut(text, "local safe_call\n", "\n    end\nend\n") .. cut(text, "local managed_object_alive\n", "\n    end\nend\n")
    .. cut(text, "local FRAME = {", "local function refresh_components(force)"):gsub("local function refresh_components%(force%)$", "")
    .. cut(text, "local function refresh_components(force)", "\nend\n")
    .. cut(text, "HJ.collect_transforms = function()", "HJ.find_joint_transform"):gsub("HJ.find_joint_transform$", "")
    .. "return { part = find_player_component, joint = HJ.find_joint, transforms = HJ.collect_transforms }", "holster", "t", G)()
local ethan = re8vr.player
ethan.parts["app.EquipManager"] = object("equip")
frame()
local before = searches
expect("a part of the player is found", H.part("app.EquipManager") == ethan.parts["app.EquipManager"])
expect("one that isn't there is missing", H.part("app.PlayerGun") == nil and select(2, H.part("app.PlayerGun")) == "missing")
local once = searches - before
for _ = 1, 50 do H.part("app.EquipManager"); H.part("app.PlayerGun") end
expect("the frame asks once (" .. once .. " searches)", searches - before == once)
local j, name, src = H.joint({ "Waist", "Hip" })
expect("a joint is found, with its name and place", j == ethan.tf.joints.Waist and name == "Waist" and src == "player")
before = searches
for _ = 1, 50 do H.joint({ "Waist", "Hip" }) end
expect("and kept for the frame", searches == before and select(2, H.joint({ "Waist", "Hip" })) == "Waist")
expect("other names are another question", H.joint({ "Chest", "Stomach" }) == ethan.tf.joints.Chest)
expect("a joint that isn't there", H.joint({ "Tail" }) == nil and select(2, H.joint({ "Tail" })) == "")
ethan.parts["app.PlayerGun"] = object("gun")
frame()
expect("the next frame sees a gun picked up", H.part("app.PlayerGun") == ethan.parts["app.PlayerGun"])
local old = ethan.parts["app.PlayerGun"]
old.alive = false; ethan.parts["app.PlayerGun"] = object("another gun")
expect("a part that went in the middle of a frame is looked up again", H.part("app.PlayerGun") == ethan.parts["app.PlayerGun"])
re8vr.player = player("Mia")
expect("another player starts fresh in the same frame", H.part("app.EquipManager") == nil and H.joint({ "Waist", "Hip" }) == re8vr.player.tf.joints.Waist)
re8vr.player = nil
expect("no player", H.part("app.EquipManager") == nil and select(2, H.part("app.EquipManager")) == "no_player")

-- the reload
re8vr.player = ethan
ethan.parts["app.PlayerGun"] = nil
text = read("re7_vr_reload.lua")
local gun = load(cut(text, "local managed_alive\n", "\n    end\nend\n") .. cut(text, "local function get_player_go()", "\nend\n")
    .. cut(text, "MR.frame_n = 0\n", "\nend\n") .. cut(text, "local function get_player_gun()", "\nend\n") .. "return get_player_gun", "reload", "t", G)()
frame(); before = searches
expect("no gun", gun() == nil)
expect("three searches", searches - before == 3)
for _ = 1, 30 do gun() end
expect("not again in the frame", searches - before == 3)
frame(); ethan.parts["app.PlayerGunPl2001"] = object("Mia's gun")
expect("the next frame sees one", gun() == ethan.parts["app.PlayerGunPl2001"] and gun() == ethan.parts["app.PlayerGunPl2001"])
ethan.parts["app.PlayerGunPl2001"].alive = false
expect("one that went isn't handed out", gun() == nil)
re8vr.status = nil
expect("the title menu has no player", gun() == nil)

-- the palms: the same verdict as with the look at every axis up front
text = read("re7_vr_ik_extension.lua")
local mats, state = nil, {}
local function palms(source) return load(source .. "\nreturn evaluate, runtime, CFG", "palms", "t", setmetatable({ get = function() return mats end, json = {} }, { __index = G }))() end
local piece = cut(text, "local PALM_AXIS_LABELS", "local function calibrate_from_current_pose"):gsub("local function calibrate_from_current_pose$", "")
    :gsub("local function get_hand_mats%(%).-\nend\n", "local function get_hand_mats() return table.unpack(get()) end\n")
local new, new_state, cfg = palms(piece)
local early, n = piece:gsub("    local _, ld, rd = score_pair", "    probe_all(lx, ly, lz, lh_m, rh_m)\n    local _, ld, rd = score_pair")
local was, was_state, was_cfg = palms(early)
assert(n == 1)
local function random_mat() local m = {} for i = 0, 3 do m[i] = { x = math.random() * 2 - 1, y = math.random() * 2 - 1, z = math.random() * 2 - 1 } end return m end
local function facing(look, s) local m = random_mat() for i = 0, 2 do m[i] = { x = look.x * s, y = look.y * s, z = look.z * s } end return m end
local same, forward = true, 0
for i = 1, 4000 do
    local head = random_mat()
    mats = { head, i % 2 == 0 and facing(head[2], i % 3 == 0 and 1 or -1) or random_mat(), i % 2 == 0 and facing(head[2], i % 5 == 0 and 1 or -1) or random_mat() }
    cfg.palm_axis, was_cfg.palm_axis = i % 6 + 1, i % 6 + 1
    local a1, a2 = new(); local b1, b2 = was()
    if a1 ~= b1 or a2 ~= b2 or new_state.fail_reason ~= was_state.fail_reason or new_state.left_palm_dot ~= was_state.left_palm_dot then same = false end
    if a2 then forward = forward + 1 end
end
expect("palms: the same verdict 4000 times (" .. forward .. " forward)", same and forward > 20)

-- characters
local char = load(read("utility/RE7Character.lua"), "char", "t", setmetatable({}, { __index = G }))()
same = true
for _, raw in ipairs({ "pl0000_Ethan", "PL2100", "Chris", "mia", "nobody", "", 7, "pl3400x", "clancy", "default" }) do
    for _ = 1, 2 do if char.normalize_profile_name(raw) ~= char.work_out_profile_name(raw) then same = false end end
end
expect("character names", same and char.normalize_profile_name(nil) == "default" and char.normalize_profile_name("pl1000") == "chris")
-- what an item's name says: worked out once, the same as before
text = read("re7_vr_holster.lua")
local id, kind, id_now, kind_now = load(cut(text, "local RE7_WEAPONS = {", "\n}\n") .. cut(text, "local HOLSTER_EXCLUDED_IDS = {", "\n}\n") .. cut(text, "local GO_NAME_TO_ITEM_ID = {", "\n}\n")
    .. cut(text, "local work_out_item_id, work_out_weapon_type\n", "local function is_burner_weapon"):gsub("local function is_burner_weapon$", "")
    .. "return work_out_item_id, work_out_weapon_type, normalize_item_id, weapon_type_for_item_id", "names", "t", G)()
same = true
local names = { "Handgun_G17", " wp1010_Handgun_Item ", "Albert_Reward", "albert_handgun", "x Albert shotgun", "Knife", "DummyAxe", "Remedy", "LiquidBomb", "CircularSaw", "", "  ", "ch9_wp_1", "nothing", "GrenadeLauncher", "Burner", "wp1140_Magnum_Item" }
for a in text:match("local GO_NAME_TO_ITEM_ID = (%b{})"):gmatch('"([%w_]+)"') do names[#names + 1] = a end
for a in text:match("local HOLSTER_EXCLUDED_IDS = (%b{})"):gmatch("([%w_]+)") do names[#names + 1] = a end
for _, n in ipairs(names) do for _ = 1, 2 do
    local i = id(n)
    if id_now(n) ~= i or kind_now(n) ~= (i and kind(i) or nil) then same = false; print("     " .. n) end
end end
expect(#names .. " item names", same and id_now(nil) == nil and id_now(7) == nil and kind_now(nil) == nil and #names > 30)
-- a player's parts and name through the mod's own small files: once a frame, only for the player, and as before without the counter
do
    G.re8vr = re8vr
    local GO = load(read("utility/GameObject.lua"), "GameObject", "t", setmetatable({ require = function() end }, { __index = G }))()
    local names = 0
    local p = player("Ethan"); p.parts["app.PlayerStatus"] = object("status")
    local call = p.call
    p.call = function(s, m, a) if m == "get_Name" then names = names + 1; return s.shown end return call(s, m, a) end
    p.shown = "Pl2000_Mia"; re8vr.player = p; ethan = p
    local other = player("someone"); other.parts["app.PlayerStatus"] = object("theirs")
    for _, counted in ipairs({ false, true }) do
        for n = 1, 3 do
            G.__ps5_frame = counted and n or nil
            before = searches; names = 0
            local ok = true
            for _ = 1, 10 do
                ok = ok and GO.get_component(p, "app.PlayerStatus") == p.parts["app.PlayerStatus"] and GO.get_component(p, "app.CH8PlayerStatus") == nil
                    and char.get_active_profile_key(p) == "mia"
            end
            expect((counted and "frame " .. n .. ": looked up once" or "no counter: every time"), ok and searches - before == (counted and 2 or 20) and names == (counted and 1 or 10))
        end
    end
    expect("someone else's part is theirs", GO.get_component(other, "app.PlayerStatus") == other.parts["app.PlayerStatus"])
    p.parts["app.CH8PlayerStatus"] = object("new"); p.shown = "pl1000"
    expect("this frame: as it was", GO.get_component(p, "app.CH8PlayerStatus") == nil and char.get_active_profile_key(p) == "mia")
    G.__ps5_frame = 4
    expect("the next one sees a new part and a new name", GO.get_component(p, "app.CH8PlayerStatus") == p.parts["app.CH8PlayerStatus"] and char.get_active_profile_key(p) == "chris")
end

-- the glasses' overlay: a player without them is looked for them every 0.35 s, one who has them is as before
do
    local now, scans, have = 100, 0, nil
    text = read("re7_vr_holster_visuals.lua")
    local bind = load("local BIND_TTL = 0.35 local LIVE = { append = nil, t = 0.0 } local alive, find_append_inventory, find_append_scene, os = ...\n"
        .. cut(text, "    local function bind_append()", "\n    end\n") .. "return bind_append", "glasses", "t", G)(
        function(o) return o ~= nil and o.alive end, function() scans = scans + 1; return have end, function() return nil end, { clock = function() return now end })
    for _ = 1, 60 do bind(); now = now + 1 / 60 end
    expect("no glasses: searched three times a second (" .. scans .. ")", scans == 3)
    have = object("glasses"); now = now + 0.36
    expect("picked up: there within 0.35 s", bind() == have and bind() == have)
    scans = 0; have.alive = false; have = nil
    expect("gone: looked for at once", bind() == nil and scans == 1)
end
-- the crosshair's rays: the same rays with the same filter as before, one query per layer
do
    text = read("re8_vr.lua")
    local made, casts = 0, {}
    local function managed(kind)
        local o = { kind = kind, opt = "", refs = 0 }
        function o:add_ref() self.refs = self.refs + 1; return self end
        function o:call(m, a, b)
            if m == "get_FilterInfo" then self.filter = self.filter or managed("filter"); return self.filter end
            if m:sub(1, 6) == "setRay" then self.ray = a .. "-" .. b elseif a == nil then self.opt = self.opt .. m .. " " else self[m] = a end
        end
        return o
    end
    local cast = load("local cast_ray_async_method, CollisionLayer = ...\n" .. cut(text, "local queries = {}", "\nend\n") .. "return cast_ray_async", "rays", "t",
        setmetatable({ sdk = { get_native_singleton = function() return "physics" end, create_instance = function(k) made = made + 1; return managed(k) end } }, { __index = G }))(
        { call = function(_, system, q, r) casts[#casts + 1] = table.concat({ system, q.kind, q.opt, q.ray, q.filter.set_Group, q.filter.set_MaskBits, q.filter.set_Layer, q.refs, tostring(q.set_FilterInfo == q.filter), r.kind }, "|") end },
        { Attack = 5, Bullet = 6 })
    local a, b = cast(nil, "p1", "q1", 5), cast(nil, "p1", "q1", nil)
    local ok = true
    for i = 2, 50 do ok = ok and cast(a, "p" .. i, "q" .. i, 5) == a and cast(b, "p" .. i, "q" .. i, 6) == b end
    ok = ok and #casts == 100 and made == 4
    for i = 1, 50 do
        for k = 0, 1 do
            ok = ok and casts[2 * i - 1 + k] == "physics|via.physics.CastRayQuery|clearOptions enableAllHits enableNearSort |p" .. i .. "-q" .. i .. "|0|4294967294|" .. 5 + k .. "|1|true|via.physics.CastRayResult"
        end
    end
    expect("100 rays, two queries, each with its ray, options and filter", ok)
end
print(failed == 0 and "PASS frame_test" or ("FAIL frame_test: " .. failed))
os.exit(failed == 0 and 0 or 1)
