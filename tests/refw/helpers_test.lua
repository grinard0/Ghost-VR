-- RE7 VR Reloaded asks these small helpers hundreds of times a frame; ours make nothing per call. Every one is cut out of
-- the script as it ships and out of the script as Andyalpa wrote it, and must give the same answers for everything a
-- REFramework object can be:   lua tests/refw/helpers_test.lua
local MOD = "pc/games/re7/reloaded/mod/reframework/autorun/"
local failed, checks = 0, 0
local function show(p) local t = {} for i = 1, p.n do t[i] = type(p[i]) == "table" and "obj" or tostring(p[i]) end return table.concat(t, ",") end

-- objects: every mix of what get_address, get_type_definition, get_Valid and call may do
local NONE, FAIL = {}, {}
local function does(v) if v == NONE then return nil end return function() if v == FAIL then error("gone") end return v end end
local objects = { false, 7, "text", setmetatable({}, { __index = function() error("not an object") end }) }
for _, addr in ipairs({ 77, 0, NONE, FAIL, "nil" }) do for _, td in ipairs({ "type", NONE, FAIL, "nil" }) do
    for _, valid in ipairs({ true, false, NONE, FAIL, "nil" }) do for _, go in ipairs({ "lives", "dead", FAIL, NONE, "nil" }) do
        local function v(x) if x == "nil" then return function() return nil end end return does(x) end
        local o = { get_address = v(addr), get_type_definition = v(td), get_Valid = v(valid), is = { valid = valid } }
        if go ~= NONE then
            o.call = function(_, m, ...)
                if go == FAIL then error("no such method") end
                if m == "get_Valid" then return v(valid) and v(valid)() end
                if m == "get_GameObject" then
                    if go == "nil" then return nil end
                    return { get_address = function() return go == "lives" and 5 or 0 end, get_type_definition = function() return 1 end, is = {} }
                end
                return m, select("#", ...), (...), "fourth"
            end
        end
        objects[#objects + 1] = o
    end end
end end
local function world(is_valid) return setmetatable({ sdk = { is_valid_obj = is_valid }, MESH = {}, H = {} }, { __index = _G }) end
local worlds = {
    world(nil), world(function() error("no") end), world(function() return true end),
    world(function(o) if type(o) ~= "table" then error("type") end return rawget(o, "is") and o.is.valid ~= false end),
}

-- one helper as it ships: from its first line to the end of its block
local function cut(text, from, to) local a = assert(text:find(from, 1, true), from); local _, b = text:find(to, a, true); return text:sub(a, assert(b, to)) end
local function read(name) local f = assert(io.open(MOD .. name, "rb")); local s = f:read("a"):gsub("\r\n", "\n"); f:close(); return s end
local function same(what, before, now, args)
    for wi, w in ipairs(worlds) do
        local a, b = assert(load(before, what .. " before", "t", w))(), assert(load(now, what, "t", w))()
        local function compare(name, ...)
            checks = checks + 1
            local x, y = table.pack(pcall(a, ...)), table.pack(pcall(b, ...))
            if show(x) ~= show(y) then failed = failed + 1; if failed < 12 then print("FAIL " .. what .. " world " .. wi .. " " .. name .. ": " .. show(x) .. " / now " .. show(y)) end end
        end
        compare("nil", nil, table.unpack(args))
        for i, o in ipairs(objects) do compare("object " .. i, o, table.unpack(args)) end
    end
end
dofile("tests/refw/helpers_before.lua")(function(file, what, from, to, before, answer, args)
    same(file .. " " .. what, before .. "\nreturn " .. answer, cut(read(file), from, to) .. "\nreturn " .. answer, args or {})
end)
print(failed == 0 and ("PASS helpers_test: " .. checks .. " answers the same") or ("FAIL helpers_test: " .. failed .. " of " .. checks))
os.exit(failed == 0 and 0 or 1)
