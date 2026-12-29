-- pc/refw/ps5vr_settings.lua's gamepad lines (742), with REFramework's Lua API played: lua test_ps5vr_settings.lua <script>
local failed, lines, frames, clock = 0, {}, {}, 0
local function check(ok, what) if not ok then failed = failed + 1; print("FAIL " .. what .. "\n  " .. table.concat(lines, "\n  ")) end end
local function method(name, params) return { get_name = function() return name end, get_num_params = function() return params or 0 end,
    get_param_types = function() return {} end } end
local device_t = { get_full_name = function() return "via.hid.GamePadDevice" end,
    get_methods = function() return { method("get_Connecting"), method("get_Button"), method("set_Connecting", 1) } end }
local state, merged_there, broken, buttons, axis = nil, false, false, 0, { x = 0, y = 0 }
local values = { get_Connecting = function() return true end, get_Button = function() if broken then error("gone") end return buttons end,
    get_AxisL = function() return axis end, get_AxisR = function() return { x = 0, y = 0 } end }
local device = { get_type_definition = function() return device_t end, call = function(_, name) return values[name]() end }
local pad_t = { get_method = function(_, name) return merged_there and name == "get_MergedDevice" and {} or nil end }
os.clock = function() return clock end
log = { info = function(text) lines[#lines + 1] = text end }
re = { on_frame = function(f) frames[#frames + 1] = f end }
reframework = { get_game_name = function() return "dmc5" end } -- not RE7, whose network part comes after this one
sdk = {
    find_type_definition = function(name) return name == "via.hid.GamePad" and pad_t or {} end,
    get_native_singleton = function(name) return name == "via.hid.GamePad" and {} or nil end, -- no renderer: the settings half rests
    call_native_func = function(_, _, name)
        if name == "get_MergedDevice" then assert(merged_there, "asked for a method this build has not") end
        return state
    end,
}
dofile(arg[1])
local function run(seconds, each)
    for _ = 1, seconds * 10 do
        clock = clock + 0.1
        if each then each() end
        for _, f in ipairs(frames) do f() end
    end
end
local head = "[ps5vr] pad: the game's own gamepad: "
run(30)
check(#lines == 1 and lines[1] == head .. "none", "no gamepad in the game (742 on pw020): said once")
state = device
run(20)
check(#lines == 2 and lines[2] == head .. "via.hid.GamePadDevice, Connecting=true", "the gamepad came")
local at = clock
run(10, function() buttons = clock - at < 1 and 0x40 or 0x2; axis = { x = -0.75, y = 0.1 } end)
buttons, axis = 0, { x = 0.02, y = 0 }
run(10)
check((lines[3] or ""):find("Connecting=true; buttons 0x42, sticks up to 0.75 and 0.00", 1, true), "what was pressed, all of it")
run(40)
check(lines[#lines] == head .. "via.hid.GamePadDevice, Connecting=true", "let go: a stick's drift is no press")
local quiet = #lines
merged_there = true
run(30)
check(#lines == quiet, "nothing changed: no line")
broken = true
run(20)
check(lines[#lines]:find("not read: ", 1, true) and lines[#lines]:find("gone", 1, true), "an engine that answers otherwise is said, not thrown")
broken = false
for i = 1, 100 do buttons = i; run(10) end
check(#lines == 60, "at most 60 lines (" .. #lines .. ")")
print(failed == 0 and "ps5vr_settings pad: all passed" or ("ps5vr_settings pad: " .. failed .. " failed"))
os.exit(failed == 0)
