"""DRIVECLUB's self-driven races (tools/console/dc_race.py): its scripts on a stand-in for the game's test helpers, in Lua.
The stand-in's intro video crashes the game when it is skipped as it starts, as the console's did on 12-28.
SPDX-License-Identifier: GPL-3.0-or-later"""
import json, pathlib, re, shutil, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
LUA = shutil.which('lua') or shutil.which('luajit')
GAME = r'''
local now, told, respond, waits, player, video, race = 0, {}, nil, {}, {UnderPlayerControl = true}, nil, nil
local plan = {%(plan)s}
global = {}
function require() end
local function tell(what) told[#told + 1] = string.format("%%.1f %%s", now, what) end
local function fire(name, data)
  for co, w in pairs(waits) do if w.event == name and (not w.test or w.test(data)) then w.done = true end end
end
AutoTest = {}
function AutoTest:WaitForSeconds(s) local till = now + s; while now < till do coroutine.yield() end end
function AutoTest:WaitForEvent(_, name, test)
  local w = {event = name, test = test}; waits[w] = w
  while not w.done do coroutine.yield() end
  waits[w] = nil
end
DriveClubTestHelpers = {}
function DriveClubTestHelpers:AddAutoPageResponse(f) respond = f end
function DriveClubTestHelpers:SwitchToAI() assert(race == "racing", "not racing"); player.UnderPlayerControl = false; tell("ai") end
function DriveClubTestHelpers:ChangeView(v) assert(race == "racing"); tell("view " .. v) end
Automation = {Go = function(...) assert(race == "front", "no front end yet"); race = now; tell("go " .. table.concat((function(t) for i, v in ipairs(t) do t[i] = tostring(v) end return t end)({...}), ",")) end}
Actor = {GetPlayer = function() return player end}
Event = {SendEvent = function(_, name, data)
  tell("send " .. name .. (data and " " .. data or ""))
  if data == "SkipVideo" then assert(video and now - video > 2, "the game crashed: skipped as it starts"); video = nil; plan.title = now + 0.3 end
  if data == "BOOT_SEQ_DONE" then assert(plan.titled, "no title page yet"); plan.front = now + 1 end
  if name == "Advance" then plan.racing = now + 6 end
end}
local quits = {%(quits)s}
local co = coroutine.create(assert(loadfile(arg[1])))
while now < %(until_)s do
  now = now + 1 / 60
  if plan.intro and now >= plan.intro then plan.intro = nil; video = now; respond("boot.introvideo") end
  if video and now - video > %(length)s then video = nil; plan.title = now end
  if plan.title and now >= plan.title then plan.title = nil; plan.titled = true; respond("boot.start") end
  if plan.front and now >= plan.front then plan.front = nil; race = "front"; fire("IsFrontEnd") end
  if type(race) == "number" and now - race > 12 then race = "loaded"; player = {UnderPlayerControl = true}; fire("AnimLibPlaySqMsg", "idle"); fire("AnimLibPlaySqMsg", "%(cameras)s") end
  if plan.racing and now >= plan.racing then plan.racing = nil; race = "racing"; fire("RaceState", "Grid"); fire("RaceState", "Racing"); player.UnderPlayerControl = true end
  if race == "racing" and quits[1] and now >= quits[1] then -- the player leaves the race, through its pages
    table.remove(quits, 1); tell("quit"); respond("pause"); respond("loading.frontend"); race = "leaving"; plan.back = now + 7; player = nil
  end
  if plan.back and now >= plan.back then plan.back = nil; race = "front"; respond("x_events.singleevent") end
  local ok, err = coroutine.resume(co)
  if not ok then print("FAILED " .. tostring(err)); os.exit(1) end
end
print(table.concat(told, "\n")); print("race " .. tostring(race) .. ", the player drives: " .. tostring(player and player.UnderPlayerControl))
'''
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print('FAIL', what)


def script(*words):
    r = subprocess.run([sys.executable, ROOT / 'tools/console/dc_race.py', 'print', *words], capture_output=True, text=True)
    return r.returncode, r.stdout


def play(out, name, text, plan='intro = 3', length=30, cameras='prerace', quits='', until=90):
    (out / f'{name}.lua').write_text(text)
    (out / 'game.lua').write_text(GAME % dict(plan=plan, length=length, cameras=cameras, quits=quits, until_=until))
    r = subprocess.run([LUA, out / 'game.lua', out / f'{name}.lua'], capture_output=True, text=True)
    return r.stdout + r.stderr


def copies():
    """Every region's copy of 1.28 is the same program: each list of them has the same five, the American one among them."""
    read = lambda p: (ROOT / p).read_text()
    ids = lambda t: re.findall(r'CUSA\d{5}', t)
    module = ids(read('ps4/payload/driveclub.c').split('k_modules[] = {')[1].split('};')[0])
    check(module[:2] == ['CUSA00003', 'CUSA00093'] and len(set(module)) == 5, f'the copies: {module}')
    check(ids(next(l for l in read('ps4/payload/main.c').splitlines() if l.strip().startswith('{"CUSA00003", 0x'))) == module, 'the same way of drawing for each')
    check(ids(next(l for l in read('app/ghost-vr/src/data/vrset.js').splitlines() if 'DRIVE_IDS =' in l)) == module, 'the app has the Driving settings for each')
    game = next(g for g in json.loads(read('tools/catalog/community.json'))['games'] if g['n'] == 'DRIVECLUB')
    check(sorted(game['i']['ps4']) == sorted(module), 'the app knows each as DRIVECLUB')
    check(all(i in read('docs/manual/driveclub.md') for i in module), 'the manual names each')


def main():
    out = pathlib.Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    for bad in ((), ('car=fe_458',), ('norway', 'speed=9'), ('nor"way',), ('norway', 'car=a b'), ('norway', 'rain=a"b')):
        check(script(*bad)[0] != 0, f'refused: {bad}')
    rc, plain = script('norway_road_circuit_02_n')
    rc2, wet = script('norway_road_circuit_02_n', 'mode=Race', 'rain=Heavy Precipitation', 'view=driverhead', 'tod=22', 'drive=none')
    check(rc == 0 and rc2 == 0, 'the scripts are made')
    copies()
    if not LUA:
        print(f'dc_race: {checks} checks, {failed} failed (no Lua here: the scripts were only written)')
        return failed
    t = play(out, 'plain', plain)
    check('race racing, the player drives: false' in t and 'go TimeTrial,norway_road_circuit_02_n,sky_mainline_v2,5,false,12,Clear,1,fe_458,2,true,0' in t, t)
    t = play(out, 'wet', wet, cameras='prerace_night')
    check('race racing, the player drives: true' in t and 'view driverhead' in t and t.count('Precipitation') == 3 and 'ma_mc_st' in t, t)
    twelve = script('norway_a', 'mode=Race', 'cars=12')[1]
    line = next(x for x in twelve.splitlines() if x.startswith('Automation.Go('))
    check('false, 11, ' in line and line.split('false, 11, ')[1].count('"') == 22, 'twelve cars: eleven others, each named\n' + line)
    check(all(script('norway_a', 'mode=Race', f'cars={n}')[0] != 0 for n in ('1', '13', 'x', '')), 'more or fewer cars than the game has')
    check('SkipVideo' not in play(out, 'short', plain, length=2) and 'racing' in play(out, 'short', plain, length=2), 'a video that ends by itself')
    check('racing' in play(out, 'none', plain, plan='title = 3'), 'no video at all')
    rc, three = script('norway_a', 'mode=Race', 'tod=9', 'then', 'chile_b', 'then', 'uk_c', 'tod=22', 'mode=TimeTrial')
    t = play(out, 'three', three, quits='70, 130', until=200)
    order = [x.split(' go ')[1].split(',')[:6] for x in t.splitlines() if ' go ' in x]
    check(rc == 0 and [(x[0], x[1], x[5]) for x in order] == [('Race', 'norway_a', '9'), ('Race', 'chile_b', '9'), ('TimeTrial', 'uk_c', '22')] and 'race racing, the player drives: false' in t, t)
    quiet = GAME.replace('race = "front"; respond("x_events.singleevent") end', 'race = "front" end')
    check(quiet != GAME, 'a front end that is not told')
    (out / 'game.lua').write_text(quiet % dict(plan='intro = 3', length=30, cameras='prerace', quits='70, 140', until_=230))
    t = subprocess.run([LUA, out / 'game.lua', out / 'three.lua'], capture_output=True, text=True).stdout
    check(t.count(' go ') == 3, 'not told of the front end: the next race all the same\n' + t)
    check(play(out, 'three', three, until=200).count(' go ') == 1, 'the next race waits for the player to leave')
    for bad in (('a', 'then'), ('a', 'then', 'tod=3'), ('a', 'rain=Dry', 'then', 'b', 'rain=Light')):
        check(script(*bad)[0] != 0, f'refused: {bad}')
    early = plain.replace('AutoTest:WaitForSeconds(4)', '')
    check('the game crashed' in play(out, 'early', early), 'the stand-in sees a video skipped as it starts')
    print(f'dc_race: {checks} checks, {failed} failed')
    return failed


sys.exit(1 if main() else 0)
