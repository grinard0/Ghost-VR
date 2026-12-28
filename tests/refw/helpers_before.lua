-- the helpers of RE7 VR Reloaded 1.0.3 as they were, for helpers_test.lua
local function call3(decl) return decl .. [[

    if not obj then return nil end
    local ok, a, b, c = pcall(function(...) return obj:call(m, ...) end, ...)
    if not ok then return nil end
    return a, b, c
end]] end
local function call1(decl) return decl .. [[

    if not obj then return nil end
    local ok, val = pcall(function(...) return obj:call(m, ...) end, ...)
    if ok then return val end
    return nil
end]] end
local function whole(decl) return decl .. [[

    if not obj then return false end
    if sdk.is_valid_obj then
        local okv, valid = pcall(function() return sdk.is_valid_obj(obj) end)
        if okv and valid == false then return false end
    end
    local ok, addr = pcall(function() return obj:get_address() end)
    if not ok or addr == nil or addr == 0 then return false end
    local ok2, td = pcall(function() return obj:get_type_definition() end)
    return ok2 and td ~= nil
end]] end
local address = [[local function managed_alive(obj)
    if obj == nil then return false end
    local ok, alive = pcall(function()
        if obj.get_address then return obj:get_address() ~= 0 end
        return true
    end)
    return ok and alive == true
end]]
local valid = [[local function managed_alive(obj)
    if not obj then return false end
    local ok, valid = pcall(function()
        if obj.get_Valid then return obj:get_Valid() end
        if obj.call then return obj:call("get_Valid") end
        return true
    end)
    if ok and valid == false then return false end
    local ok2, addr = pcall(function() return obj:get_address() end)
    if ok2 and (addr == nil or addr == 0) then return false end
    return true
end]]
local function joint(name) return "local function " .. name .. [[(j)
    if not j then return false end
    local ok = false
    pcall(function()
        if j.get_address then ok = (j:get_address() or 0) ~= 0 else ok = true end
    end)
    return ok
end]] end
local usable = [[

local function weapon_component_usable(weapon)
    if not weapon or not managed_object_alive(weapon) then return false end
    local ok = false
    pcall(function()
        local go = weapon:call("get_GameObject")
        if go and managed_object_alive(go) then ok = true end
    end)
    return ok
end]]
return function(check)
    local END = "\n    end\nend\n"
    check("re7_vr_holster.lua", "safe_call", "local safe_call\n", END, call3("local function safe_call(obj, m, ...)"), "safe_call", { "f", 1, nil })
    check("re7_vr_holster.lua", "managed_object_alive", "local managed_object_alive\n", END, whole("local function managed_object_alive(obj)"), "managed_object_alive")
    check("re7_vr_holster.lua", "weapon_component_usable", "local managed_object_alive\n", "rawset(_G, \"__re7_weapon_component_usable\", weapon_component_usable)\n",
        whole("local function managed_object_alive(obj)") .. usable, "weapon_component_usable")
    check("re7_vr_holster_visuals.lua", "safe_call", "do\n    local function do_call(obj, m, ...)", END, call3("function H.safe_call(obj, m, ...)"), "H.safe_call", { "f", 1, nil })
    check("re7_vr_holster_visuals.lua", "managed_alive", "do\n    local function there(obj)", END, whole("function H.managed_alive(obj)"), "H.managed_alive")
    check("re7_vr_holster_visuals.lua", "alive", "    local function address_of(obj)", "addr ~= nil and addr ~= 0\n    end\n", [[local function alive(obj)
        if obj == nil then return false end
        local ok, addr = pcall(function() return obj:get_address() end)
        return ok and addr ~= nil and addr ~= 0
    end]], "alive")
    check("re7_vr_reload.lua", "managed_alive", "local managed_alive\n", END, whole("local function managed_alive(obj)"), "managed_alive")
    for _, f in ipairs({ "re7_vr_ammo_hud", "re7_killswitch", "re7_vr_interaction_gate", "re7_vr_haptics" }) do
        check(f .. ".lua", "managed_alive", "local managed_alive\n", END, address, "managed_alive")
    end
    check("re7_vr_ammo_hud.lua", "safe_call", "local managed_alive\n", "        if ok then return res end\n        return nil\n    end\nend\n", address .. [[

local function safe_call(obj, method, ...)
    if not managed_alive(obj) then return nil end
    local ok, res = pcall(function(...) return obj:call(method, ...) end, ...)
    if ok then return res end
    return nil
end]], "safe_call", { "f", 1, nil })
    check("re7_vr_inspect_grab.lua", "managed_alive", "local managed_alive\n", END, valid, "managed_alive")
    check("re7_vr_inspect_grab.lua", "ig_safe_call", "    local ig_safe_call\n", "\n        end\n    end\n", call1("local function ig_safe_call(obj, m, ...)"), "ig_safe_call", { "f", 1, nil })
    check("re7_vr_physical_grab.lua", "managed_alive", "local managed_alive\n", END, valid, "managed_alive")
    check("re7_vr_physical_grab.lua", "safe_call", "local safe_call\n", END, call3("local function safe_call(obj, m, ...)"), "safe_call", { "f", 1, nil })
    check("re7_vr_physical_grab.lua", "grab_safe_call", "local grab_safe_call\n", END, call1("local function grab_safe_call(obj, m, ...)"), "grab_safe_call", { "f", 1, nil })
    check("re7_vr_physical_grab.lua", "joint_alive_grab", "local joint_alive_grab\n", END, joint("joint_alive_grab"), "joint_alive_grab")
    check("re7_vr_hand_gestures.lua", "joint_alive", "local joint_alive\n", END, joint("joint_alive"), "joint_alive")
    check("re7_vr_hand_poser.lua", "joint_ptr_alive", "local joint_ptr_alive\n", END, joint("joint_ptr_alive"), "joint_ptr_alive")
    check("re7_vr_reload_ext.lua", "alive", "        local function there(obj)", "a == true\n        end\n", (address:gsub("managed_alive", "alive", 1)), "alive")
    check("re7_vr_ik_extension.lua", "alive", "local alive\n", END, [[local function alive(o)
    if o == nil then return false end
    local ok = pcall(function() if o.get_address then o:get_address() end end)
    return ok
end]], "alive")
    check("re7_psvr2_triggers.lua", "alive", "local function address_of(object)", "addr ~= 0\nend\n", [[local function alive(object)
    if object == nil then return false end
    local ok, addr = pcall(function() return object:get_address() end)
    return ok and addr ~= nil and addr ~= 0
end]], "alive")
    check("re7_vr_drop_physics.lua", "MESH._managed_alive", "function MESH._ask_valid(obj)", "    return true\nend\n", [[function MESH._managed_alive(obj)
    if obj == nil then return false end
    local ok, valid = pcall(function() return obj:call("get_Valid") end)
    if ok and valid ~= nil then return valid == true end
    return true
end]], "MESH._managed_alive")
end
