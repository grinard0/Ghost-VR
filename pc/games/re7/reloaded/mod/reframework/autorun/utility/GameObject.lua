local GameObject = {}

GameObject.type = sdk.find_type_definition("via.GameObject")

local known_typeofs = {}

-- Ghost VR: the same few parts of the player are looked up again and again in a frame; each is looked up once in it.
local parts_of, parts_at, parts = nil, -1, {}
local function part_of_player(player, name, t)
    local frame = rawget(_G, "__ps5_frame")
    if frame == nil then return player:call("getComponent(System.Type)", t) end
    if frame ~= parts_at or not rawequal(player, parts_of) then
        parts_of, parts_at, parts = player, frame, {}
    end
    local part = parts[name]
    if part == nil then
        part = player:call("getComponent(System.Type)", t)
        parts[name] = part or false
    end
    return part or nil
end

function GameObject.get_component(game_object, type_obj)
    if type(type_obj) == "string" then
        local t = known_typeofs[type_obj] or sdk.typeof(type_obj)

        if t == nil then 
            return nil
        end
    
        known_typeofs[type_obj] = t
        local vr = rawget(_G, "re8vr")
        if type(vr) == "table" and vr.player ~= nil and rawequal(game_object, vr.player) then
            return part_of_player(game_object, type_obj, t)
        end
        return game_object:call("getComponent(System.Type)", t)
    else
        return game_object:call("getComponent(System.Type)", type_obj)
    end
end

function GameObject.get_transform(game_object)
    return game_object:call("get_Transform")
end

function GameObject.get_components(game_object)
    local transform = GameObject.get_transform(game_object)

    if not transform then
        return {}
    end

    return game_object:call("get_Components"):get_elements()
end

function GameObject.create(name, folder)
    if folder == nil then
        return sdk.call_native_func(nil, GameObject.type, "create(System.String)", name)
    else
        return sdk.call_native_func(nil, GameObject.type, "create(System.String, via.Folder)", name, folder)
    end
end

return GameObject