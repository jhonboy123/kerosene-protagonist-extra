// Kerosene - Vehicle spawner and vehicle options.
//
// Spawning goes through ViceHook's spawnVehicle (the game's async creation task, pinned until it
// completes: tried in game 2026-12-01). Model keys are 64-bit, built from model names
// (util::modelKey), and the list only shows models the game accepts (models::validateSome).
#include "kerosene.h"

#include <map>

namespace vehicles {
namespace {
// ---- spawner state ----
bool g_spawnInside = true, g_despawnPrev = true, g_showRejected = false;
Vehicle g_last;
std::vector<Vehicle> g_spawned;  // what this spawner made that may still exist, oldest first
int g_catMenu = -1, g_searchMenu = -1;
int g_cat = 0;
std::string g_lastName;
double g_nextPrune = 0;

// Spawn requests wait here for the worker. One job takes them all, in order; with Despawn Previous on only the
// newest is kept, so a second click while the first car is still coming makes one car, not two.
struct Request { uint64_t key; std::string label; std::string setup; };  // setup: vehicles.txt's 4th column (vpresets)

// Versions (0.9.2): the preset Kerosene put on each car it made or changed, so capturing it keeps it.
struct Version { Vehicle v; uint32_t preset; };
std::vector<Version> g_versions;
std::map<uint64_t, int> g_presetTurn;  // model key ^ row name -> the next of the row's presets
uint32_t presetOf(const Vehicle& v) {
    for (const Version& x : g_versions) if (x.v == v) return x.preset;
    return 0;
}
void rememberPreset(const Vehicle& v, uint32_t preset) {
    g_versions.erase(std::remove_if(g_versions.begin(), g_versions.end(), [&](const Version& x) { return x.v == v || !game::exists(x.v); }),
                     g_versions.end());
    if (preset) g_versions.push_back({v, preset});
}

std::vector<Request> g_requests;
bool g_spawnJob = false;

// ---- options state ----
bool g_god = false, g_autoRepair = false;
int g_power = 0;       // index into kPower
int g_topSpeed = 0;    // percent added (MODIFY_VEHICLE_TOP_SPEED)
double g_nextSlow = 0;
const float kPower[] = {1.0f, 1.5f, 2.0f, 3.0f, 5.0f, 10.0f, 25.0f, 50.0f};
const char* const kPowerNames[] = {"x1 (stock)", "x1.5", "x2", "x3", "x5", "x10", "x25", "x50"};
int g_rgb[6] = {255, 62, 165, 46, 230, 255};  // primary R G B, secondary R G B (kept for when a setter exists)

bool shown(const models::Model& m) { return m.state >= 0 || g_showRejected; }

std::string modelDesc(const models::Model& m) {
    const char* st = m.state > 0 ? "accepted by the game" : m.state < 0 ? "REJECTED by this game build" : "not checked yet";
    return util::fmt("%s  |  model \"%s\", key 0x%016llX, %s.", m.category.c_str(), m.name.c_str(),
                     (unsigned long long)m.key, st);
}

// ---- where a new vehicle goes ----------------------------------------------------------------------------------
// Issue #8 and the 0.9.1 test after it. Three things made spawned cars fight, fall through the ground or blow up:
//  * the new car was made 5 m ahead of *you*: sitting in your last car, that's inside its bonnet;
//  * the old car was meant to go first, but getting you out of it takes the game more than a frame, so it was still
//    there when the new one was made in its place (the first 0.9.1 test: "above it, then under it, then gone");
//  * the car you sit in kept rolling while the game made the new one, into the new one's spot.
// So: every spot is checked against the footprints (the game's model dimensions) of everything still there, right
// before the vehicle is made; the car you're in is held still meanwhile and only deleted once you're in the new one;
// the height comes from the model's own size and the ground there; and a vehicle that sinks through the ground in its
// first half second is put back.
constexpr uint64_t kGetModelDimensions = 0x2FAB58182347222Aull;
constexpr float kGap = 1.2f;  // clear space kept between two vehicles' boxes

struct Footprint { float halfLen = 2.6f, halfWid = 1.15f, bottom = 1.0f; };  // bottom: origin height above the model's lowest point
struct Box { float x, y, z, heading, halfLen, halfWid; };
struct Spot { Vector3 pos; float heading = 0.f; float ground = 0.f; bool level = false; };

// GET_MODEL_DIMENSIONS (corroborated in the NativeDB, not verified): two vectors, read into 32-byte buffers so either
// vector layout fits. Anything implausible keeps the defaults (a typical car, its origin 1 m above its wheels' base:
// spawned a little high rather than in the ground). Cached per model.
Footprint footprint(uint64_t key) {
    static std::vector<std::pair<uint64_t, Footprint>> cache;
    static int reported = 0;
    for (const auto& c : cache)
        if (c.first == key) return c.second;
    Footprint f;
    alignas(16) float mn[8] = {}, mx[8] = {};
    if (key && game::nativeOk(kGetModelDimensions))
        vh::invoke<void>(kGetModelDimensions, key, reinterpret_cast<Any>(mn), reinterpret_cast<Any>(mx));
    const float w = mx[0] - mn[0], l = mx[1] - mn[1], h = mx[2] - mn[2];
    const bool ok = std::isfinite(w) && std::isfinite(l) && std::isfinite(h) && w > 0.3f && w < 15.f && l > 0.5f && l < 40.f &&
                    h > 0.3f && h < 25.f && mn[2] < 0.f && mn[2] > -6.f;
    if (ok) {
        f.halfWid = std::max(std::fabs(mn[0]), std::fabs(mx[0]));
        f.halfLen = std::max(std::fabs(mn[1]), std::fabs(mx[1]));
        f.bottom = -mn[2];
    }
    if (reported < 3) {  // enough to see in ViceHook.log whether the game answers
        ++reported;
        util::log("spawn: model 0x%016llX is %.1f x %.1f m, origin %.2f m above its base (%s)", (unsigned long long)key,
                  f.halfLen * 2, f.halfWid * 2, f.bottom, ok ? "the game's dimensions" : "no dimensions from the game: a typical car's");
    }
    if (cache.size() < 256) cache.emplace_back(key, f);
    return f;
}

Box boxOf(const Vehicle& v) {
    const Vector3 p = game::coords(v);
    const Footprint f = footprint(game::modelOf(v));
    return Box{p.x, p.y, p.z, game::heading(v), f.halfLen, f.halfWid};
}

// Two boxes on the ground plane (separating axes), `gap` metres apart at least; boxes on another level don't touch.
bool overlap(const Box& a, const Box& b, float gap) {
    if (std::fabs(a.z - b.z) > 3.5f) return false;
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float reach = std::hypot(a.halfLen, a.halfWid) + std::hypot(b.halfLen, b.halfWid) + gap;
    if (dx * dx + dy * dy > reach * reach) return false;
    const float axes[4][2] = {{-std::sin(a.heading), std::cos(a.heading)}, {std::cos(a.heading), std::sin(a.heading)},
                              {-std::sin(b.heading), std::cos(b.heading)}, {std::cos(b.heading), std::sin(b.heading)}};
    auto radius = [](const Box& o, const float* u) {
        const float fx = -std::sin(o.heading), fy = std::cos(o.heading);
        return o.halfLen * std::fabs(fx * u[0] + fy * u[1]) + o.halfWid * std::fabs(fy * u[0] - fx * u[1]);
    };
    for (const auto& u : axes)
        if (std::fabs(dx * u[0] + dy * u[1]) > radius(a, u) + radius(b, u) + gap) return false;
    return true;
}

bool ours(const Vehicle& v) {
    if (!v.valid()) return false;
    for (const Vehicle& o : g_spawned)
        if (o == v) return true;
    return false;
}

void prune() {
    g_spawned.erase(std::remove_if(g_spawned.begin(), g_spawned.end(), [](const Vehicle& v) { return !game::exists(v); }),
                    g_spawned.end());
    if (!game::exists(g_last)) g_last = Vehicle{};
}

// Everything a new vehicle must keep clear of, as it is right now: the vehicles around you (traffic, parked cars,
// the one you're in, every one this spawner made that still exists) and you.
std::vector<Box> obstacles() {
    std::vector<Vehicle> vs = game::nearbyVehicles(60.f, 64);
    Vehicle mine = game::vehicle();
    if (mine.valid()) vs.push_back(mine);
    for (const Vehicle& v : g_spawned) vs.push_back(v);
    std::vector<Box> out;
    for (size_t i = 0; i < vs.size(); ++i) {
        bool dup = false;
        for (size_t j = 0; j < i && !dup; ++j) dup = vs[j] == vs[i];
        if (dup || !game::exists(vs[i])) continue;
        out.push_back(boxOf(vs[i]));
    }
    Ped me = game::me();
    if (!mine.valid() && game::exists(me)) {
        const Vector3 p = game::coords(me);
        out.push_back(Box{p.x, p.y, p.z, 0.f, 0.6f, 0.6f});
    }
    return out;
}

bool clear(const Box& b, const std::vector<Box>& obs) {
    for (const Box& o : obs)
        if (overlap(b, o, kGap)) return false;
    return true;
}

// A clear spot near you for a vehicle of footprint `fp`. Beside You: a row just past your front, then beside you,
// then further rows ahead and behind, side by side like a car park, all facing your way (`sideFirst`: beside you
// before ahead of you, for when you're moving). Its height: the ground there plus
// the model's own base height, when that ground is on your level. False when nothing nearby is clear: a crowded spot
// makes nothing rather than an overlap.
bool findSpot(const Footprint& fp, bool sideFirst, Spot* out) {
    Ped me = game::me();
    if (!game::exists(me)) return false;
    const Vehicle mine = game::vehicle();
    const Entity ref = mine.valid() ? mine : me;
    const Vector3 rp = game::coords(ref);
    const float rh = game::heading(ref);
    const Footprint rf = mine.valid() ? footprint(game::modelOf(mine)) : Footprint{0.5f, 0.5f, 1.0f};
    const std::vector<Box> obs = obstacles();

    // The ground under you: the probe answers the highest surface (a bridge above you counts), so only one that's
    // just under you is believed; else your own height says where it is.
    float baseZ = rp.z - rf.bottom;
    { float gz; if (game::groundZ(rp, &gz) && gz <= rp.z + 0.5f && gz > rp.z - rf.bottom - 3.f) baseZ = gz; }

    const float fx = -std::sin(rh), fy = std::cos(rh), rx = std::cos(rh), ry = std::sin(rh);
    const float ahead = rf.halfLen + kGap + 0.8f + fp.halfLen;  // the first row: just past your front
    const float rowStep = fp.halfLen * 2.f + kGap + 0.8f;
    const float side = fp.halfWid * 2.f + kGap + 0.6f;
    const float beside = rf.halfWid + kGap + 0.6f + fp.halfWid;
    std::vector<std::pair<float, float>> local;  // (right, forward) from you
    if (sideFirst) { local.push_back({beside, 0.f}); local.push_back({-beside, 0.f}); }
    for (int row = 0; row < 3; ++row) {
        const float f = ahead + rowStep * row;
        local.push_back({0.f, f});
        for (int k = 1; k <= 3; ++k) { local.push_back({side * k, f}); local.push_back({-side * k, f}); }
        if (row == 0 && !sideFirst) { local.push_back({beside, 0.f}); local.push_back({-beside, 0.f}); }
    }
    for (int k = 0; k <= 2; ++k) {
        const float b = -(rf.halfLen + kGap + 0.8f + fp.halfLen);
        local.push_back({side * k, b});
        if (k) local.push_back({-side * k, b});
    }
    // 0 level ground, 1 no ground found there, 2 ground well below you (a drop: it lands); ground well above you
    // (a hillside, a wall, a roof over a tunnel) is never used: that's where a car ends up inside something.
    int bestRank = 3;
    for (const auto& l : local) {
        const float x = rp.x + rx * l.first + fx * l.second, y = rp.y + ry * l.first + fy * l.second;
        float gz = 0.f;
        const bool found = game::groundZ(game::vec(x, y, 0.f), &gz);
        if (found && gz > baseZ + 2.5f) continue;
        const int rank = !found ? 1 : gz > baseZ - 2.5f ? 0 : 2;
        if (rank >= bestRank) continue;
        const float ground = rank == 0 ? gz : baseZ;
        if (!clear(Box{x, y, ground + fp.bottom, rh, fp.halfLen, fp.halfWid}, obs)) continue;
        *out = Spot{game::vec(x, y, ground + fp.bottom + 0.35f), rh, ground, rank == 0};
        bestRank = rank;
        if (rank == 0) break;
    }
    return bestRank < 3;
}

// Deletes vehicles this spawner made, never one you sit in (that one is returned, with any that wouldn't go).
std::vector<Vehicle> removeNow(const std::vector<Vehicle>& which) {
    std::vector<Vehicle> left, tried;
    const Vehicle cur = game::vehicle();
    for (Vehicle v : which) {
        if (!game::exists(v)) continue;
        if (v == cur) { left.push_back(v); continue; }
        Vehicle d = v;
        game::deleteEntity(d);
        tried.push_back(v);
    }
    if (tried.empty()) return left;
    WAIT(0);  // the physics world lets go of the deleted bodies before anything takes their place
    for (Vehicle v : tried) {
        if (!game::exists(v)) continue;
        Vehicle d = v;  // once more, then it stays (and counts as an obstacle)
        if (!game::deleteEntity(d)) left.push_back(v);
    }
    return left;
}

// Vehicles just made, watched by tick for their first second.
struct Watch { Vehicle v; Spot spot; std::string label; double until; };
std::vector<Watch> g_watch;

// Puts the requested version on a new car: a captured car's exact preset (the one of its kit's presets that gives its
// parts), or the next of a row's presets (Police Lowline: its six). Returns the label to show. Worker fiber.
std::string applySetup(const Vehicle& v, uint64_t key, const std::string& text, const std::string& label) {
    const vpresets::Setup s = vpresets::decode(text);
    if (s.empty() || !game::exists(v)) return label;
    for (int i = 0; i < 3 && game::exists(v); ++i) WAIT(0);  // its parts are set up in its first frames
    const std::string shown = s.name.empty() ? label : s.name;
    uint32_t preset = s.preset;
    if (!preset && !s.items.empty()) preset = vpresets::matchParts(v, s.presets, s.items);
    if (!preset && !s.presets.empty()) {  // the next one each spawn: they differ by department and livery
        int& turn = g_presetTurn[key ^ util::joaat(shown.c_str())];
        preset = s.presets[size_t(turn % int(s.presets.size()))];
        ++turn;
    }
    if (preset && vpresets::apply(v, preset)) {
        rememberPreset(v, preset);
        // The kit switch swaps body parts in over the next frames; one tester's Police Stockade came out as
        // wheels and lights only. Make sure the car is drawn once its new parts are in.
        for (int i = 0; i < 10 && game::exists(v); ++i) WAIT(0);
        if (game::exists(v)) ENTITY::SET_ENTITY_VISIBLE(v, TRUE);
    }
    util::log("spawn \"%s\": preset 0x%08X, kit now 0x%08X, %zu parts", shown.c_str(), preset, vpresets::kitOf(v), vpresets::items(v).size());
    return shown;
}

void spawnNow(uint64_t key, const std::string& label0, const std::string& setup) {
    std::string label = label0;
    Ped p = game::me();
    if (!p.valid()) return;
    const bool isVehicle = game::modelIsVehicle(key), valid = game::modelValid(key);
    util::log("spawn \"%s\": key 0x%016llX, IS_MODEL_VALID %d, IS_MODEL_A_VEHICLE %d", label.c_str(),
              (unsigned long long)key, valid, isVehicle);
    if (!valid && !isVehicle) {
        util::notify("\"%s\" isn't a model in this game build (key 0x%016llX)", label.c_str(), (unsigned long long)key);
        return;
    }
    // Stream the model in first, as ViceHook's own spawn test does (spawnlab.cpp): its in-game spawns used
    // models that were already loaded, and the SDK's spawnVehicle doesn't request one itself. Before anything is
    // deleted, so nothing is gone while it loads.
    const bool loaded = game::loadModel(key, 5000);
    util::log("spawn \"%s\": model loaded %d", label.c_str(), loaded);
    prune();
    const Footprint fp = footprint(key);
    const Vehicle cur = game::vehicle();
    const bool inOld = g_despawnPrev && ours(cur);  // the car you sit in is one that has to go
    const bool seat = g_spawnInside || inOld;
    const float speed = cur.valid() ? ENTITY::GET_ENTITY_SPEED(cur) : 0.f;

    // 2. The car you're in holds still while the new one is made, so it can't roll into the new one's spot.
    const bool held = cur.valid() && game::exists(cur);
    if (held) ENTITY::FREEZE_ENTITY_POSITION(cur, TRUE);
    auto release = [&] { if (held && game::exists(cur)) ENTITY::FREEZE_ENTITY_POSITION(cur, FALSE); };

    // 3. A spot clear of everything there now (your car included), then the vehicle.
    Spot spot;
    if (!findSpot(fp, cur.valid() && speed > 3.f && !seat, &spot)) {
        release();
        game::releaseModel(key);
        util::notify("No clear spot near you for %s: move somewhere more open", label.c_str());
        return;
    }
    Vehicle v;
    bool ok = game::createVehicle(key, spot.pos, spot.heading, &v);
    if (!ok) {
        util::log("spawn \"%s\": first attempt failed, retrying once", label.c_str());
        WAIT(250);
        game::loadModel(key, 2000);
        ok = game::createVehicle(key, spot.pos, spot.heading, &v);
    }
    game::releaseModel(key);
    if (!ok) {
        release();
        util::notify("Couldn't spawn %s (ViceHook.log has the reason)", label.c_str());
        return;
    }
    int removed = 0;
    if (g_despawnPrev) {
        const size_t before = g_spawned.size();
        g_spawned = removeNow(g_spawned);
        removed = int(before - g_spawned.size());
    }
    g_spawned.push_back(v);
    if (!setup.empty()) label = applySetup(v, key, setup, label);
    // No trackers (0.9.2): many factory presets fit one, and so does every police preset. Taken off over the next
    // frames (vtrackers::tick); a plain spawn may be put on a tracker-free preset, a police / captured version keeps its own.
    if (vtrackers::enabled()) vtrackers::watch(v, !setup.empty(), label);
    g_last = v;
    g_lastName = label;

    // 4. Into the new one, then the old one you were in goes (held still until then).
    if (seat) {
        PED::SET_PED_INTO_VEHICLE(game::me(), v, -1);
        for (int i = 0; i < 20 && game::vehicle() != v; ++i) WAIT(0);
    }
    bool oldGone = false;
    if (inOld && game::vehicle() != cur) {
        Vehicle d = cur;
        oldGone = game::deleteEntity(d);
        for (int i = 0; !oldGone && i < 10; ++i) {
            WAIT(0);
            oldGone = !game::exists(cur);
        }
        if (oldGone) g_spawned.erase(std::remove(g_spawned.begin(), g_spawned.end(), cur), g_spawned.end());
        removed += oldGone ? 1 : 0;
    }
    if (!oldGone) release();
    if (seat && game::vehicle() == v && speed > 2.f) VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, speed, FALSE);
    util::log("spawn \"%s\": made at (%.1f, %.1f, %.1f) heading %.2f, ground %s %.1f, %d earlier removed%s, %s", label.c_str(),
              spot.pos.x, spot.pos.y, spot.pos.z, spot.heading, spot.level ? "found at" : "assumed at", spot.ground, removed,
              inOld && !oldGone ? " (previous vehicle still present)" : "",
              seat ? (game::vehicle() == v ? "you're in it" : "you didn't get in") : "you stay where you are");
    util::notify("Spawned %s", label.c_str());

    // 5. Its first second is watched (vehicles::tick): one that sinks through the ground is put back.
    g_watch.push_back({v, spot, label, util::now() + 1.0});
}

// label: what to show (the typed text for typed spawns, the pretty name for list entries).
void spawn(uint64_t key, const std::string& label, const std::string& setup = std::string()) {
    if (g_despawnPrev) g_requests.clear();  // one at a time: the newest request replaces one still waiting
    if (g_requests.size() >= 8) return util::notify("Still spawning: wait for the vehicles already on their way");
    g_requests.push_back({key, label, setup});
    if (g_spawnJob) return;  // the job that's queued or running takes this one too
    g_spawnJob = jobs::post("Spawning a vehicle", [] {
        while (!g_requests.empty()) {
            const Request r = g_requests.front();
            g_requests.erase(g_requests.begin());
            spawnNow(r.key, r.label, r.setup);
        }
        g_spawnJob = false;
    });
    if (!g_spawnJob) g_requests.clear();
}

// Puts the model of the vehicle you're in, with its exact key and version, in vehicles_captured.txt under "Captured".
void captureCurrent() {
    Vehicle v = game::vehicle();
    if (!v.valid()) return util::notify("Get in the vehicle you want to add first");
    const uint64_t key = game::modelOf(v);
    const models::Model* known = models::find(models::VEHICLES, key);
    const std::string name = known ? known->name : util::fmt("0x%016llX", (unsigned long long)key);
    // Its version too (0.9.2): a police car is the plain model with a police preset (its police kit, lightbar, sirens,
    // livery), so the key alone gave the plain car back. Its kit's presets and its parts are saved with it, under a
    // name you give it; spawned again, the preset that gives those parts is applied.
    vpresets::Setup s;
    s.preset = presetOf(v);              // a preset Kerosene put on it, if it did
    s.presets = vpresets::possible(v);   // else the one of its kit's presets that gives its parts, found when spawned
    s.items = vpresets::items(v);
    util::log("capture %s: kit 0x%08X, %zu parts, %zu presets, preset 0x%08X", name.c_str(), vpresets::kitOf(v), s.items.size(),
              s.presets.size(), s.preset);
    ui::textInput("Name it (e.g. Police Lowline):", models::prettyName(name), [s, key, name](const std::string& typed) {
        vpresets::Setup c = s;
        c.name = util::trim(typed).empty() ? models::prettyName(name) : util::trim(typed);
        const std::string setup = vpresets::encode(c);
        const std::string line = util::fmt("Captured|%s|0x%016llX|%s\n", name.c_str(), (unsigned long long)key, setup.c_str());
        const std::wstring path = util::dataDir() + L"vehicles_captured.txt";  // its own file: an update's vehicles.txt replaces the old one
        FILE* f = _wfopen(path.c_str(), L"ab");
        if (!f) return util::notify("Couldn't open vehicles_captured.txt to add it");
        fwrite(line.data(), 1, line.size(), f);
        fclose(f);
        models::load();
        util::log("captured vehicle model %s (0x%016llX): %s", name.c_str(), (unsigned long long)key, setup.c_str());
        util::notify(c.empty() ? "Added %s under Captured (its version couldn't be read: it spawns as the plain car)"
                               : "Added %s under Captured", c.name.c_str());
        ui::refresh();
    });
}

void addModelItems(ui::Menu& menu, const std::vector<int>& idx, const std::string& filter) {
    auto& all = models::list(models::VEHICLES);
    std::string f = util::lower(filter);
    std::vector<std::string> seen;
    for (int i : idx) {
        const models::Model& m = all[size_t(i)];
        if (!shown(m)) continue;
        if (!f.empty() && util::lower(m.name).find(f) == std::string::npos &&
            util::lower(models::prettyName(m.name)).find(f) == std::string::npos)
            continue;
        const std::string id = util::fmt("%016llX|", (unsigned long long)m.key) + m.setup;
        if (std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
        seen.push_back(id);
        uint64_t key = m.key;
        std::string pretty = models::prettyName(m.name);
        const std::string setup = m.setup;
        if (!setup.empty()) {  // a version: its name ("Police Lowline")
            const vpresets::Setup s = vpresets::decode(setup);
            pretty = !s.name.empty() ? s.name : pretty + " (captured version)";
        }
        menu.action(pretty, modelDesc(m), [key, pretty, setup] { spawn(key, pretty, setup); });
        if (m.state < 0) menu.na();
    }
}

int visibleCount(const models::Category& c) {
    auto& all = models::list(models::VEHICLES);
    int n = 0;
    for (int i : c.items) n += shown(all[size_t(i)]) ? 1 : 0;
    return n;
}

void searchPrompt(int menuId) {
    ui::textInput("Search vehicles (part of a name):", ui::get(menuId).filter, [menuId](const std::string& s) {
        ui::get(menuId).filter = s;
        ui::refresh();
    });
}

// ---- options helpers ----
void repair(Vehicle v) {
    VEHICLE::SET_VEHICLE_FIXED(v);
    VEHICLE::SET_VEHICLE_ENGINE_HEALTH(v, 1000.f);
    VEHICLE::SET_VEHICLE_BODY_HEALTH(v, 1000.f);
    VEHICLE::SET_VEHICLE_PETROL_TANK_HEALTH(v, 1000.f);
    VEHICLE::SET_VEHICLE_DIRT_LEVEL(v, 0.f);
}
Vehicle needVehicle() {
    Vehicle v = game::vehicle();
    if (!v.valid()) util::notify("Get in a vehicle first");
    return v;
}

}  // namespace

float baseHeight(const Entity& v) { return footprint(game::modelOf(v)).bottom; }

int buildSpawner() {
    int id = ui::create("Vehicle Spawner", "vehicle_spawner");
    g_catMenu = ui::create("Category", "vehicle_category");
    g_searchMenu = ui::create("Search Vehicles", "vehicle_search");

    ui::get(g_catMenu).rebuild = [](ui::Menu& m) {
        auto& cats = models::categories(models::VEHICLES);
        if (g_cat < 0 || g_cat >= int(cats.size())) return;
        m.title = cats[size_t(g_cat)].name;
        m.action("Search in " + m.title, "Filter this category by name.", [] { searchPrompt(ui::currentMenu()); });
        if (!m.filter.empty()) m.action("Clear Search", "Show the whole category again.", [] { ui::get(ui::currentMenu()).filter.clear(); ui::refresh(); });
        addModelItems(m, cats[size_t(g_cat)].items, m.filter);
    };
    ui::get(g_searchMenu).rebuild = [](ui::Menu& m) {
        m.action("Search...", "Type part of a model name, e.g. \"dom\" for every Dominator.", [] { searchPrompt(g_searchMenu); })
            .val([] { return ui::get(g_searchMenu).filter.empty() ? std::string("(type)") : "\"" + ui::get(g_searchMenu).filter + "\""; });
        if (ui::get(g_searchMenu).filter.empty()) return;
        std::vector<int> all(models::list(models::VEHICLES).size());
        for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
        addModelItems(m, all, m.filter);
    };

    ui::get(id).rebuild = [](ui::Menu& m) {
        m.toggle("Spawn Inside", &g_spawnInside, "Seat you in the driver's seat as soon as it spawns. Off: it appears in the "
                 "nearest clear spot in front of you.")
            .toggle("Despawn Previous", &g_despawnPrev, "Remove earlier spawned vehicles once the new vehicle is ready. Off keeps them.")
            .toggle("No Trackers", &vtrackers::enabled(), "Every vehicle you spawn comes without a tracker. In GTA VI a tracker is "
                    "a part from the car's factory preset (most police, military and expensive cars have one): it's taken off "
                    "with the game's own remove call and checked again 1.5 s and 5 s later. If it won't come off, a plain "
                    "spawn gets one of its model's tracker-free presets (paint and trim can differ); a police version keeps its "
                    "look. Vehicle Options > Remove Tracker does it for the car you're in.")
            .action("Delete Last Spawned", "Remove the last vehicle you spawned.", [] {
                if (!game::exists(g_last)) return util::notify("Nothing to delete");
                if (game::vehicle() == g_last) TASK::CLEAR_PED_TASKS_IMMEDIATELY(game::me(), FALSE, FALSE);
                util::notify(game::deleteEntity(g_last) ? "Deleted %s" : "Couldn't delete %s", g_lastName.c_str());
                prune();
            })
            .val([] { return game::exists(g_last) ? g_lastName : std::string(); })
            .link("Search All Vehicles", g_searchMenu, "Find any vehicle by name.")

            .action("Spawn by Model Name...",
                    "Type an internal model name exactly as in the game files (e.g. banshee), or a 64-bit key (0x...) "
                    "from the ViceHook console's GET_ENTITY_MODEL veh.", [] {
                ui::textInput("Model name or 0x key:", "", [](const std::string& typed) {
                    std::string s = util::trim(typed);
                    if (s.empty()) return;
                    bool hex = s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
                    spawn(hex ? strtoull(s.c_str() + 2, nullptr, 16) : util::modelKey(s), s);  // label: exactly as typed
                });
            })
            .action("Add Current Vehicle to List", "Sit in any vehicle (a police car, a mission car...) and press this: its exact "
                    "model and its version (a police car's police preset: lightbar, sirens, livery) are saved under Captured "
                    "(vehicles_captured.txt) with a name you give it, so you can "
                    "spawn it the same way any time.", [] { captureCurrent(); });
        auto& cats = models::categories(models::VEHICLES);
        for (size_t c = 0; c < cats.size(); ++c) {
            int n = visibleCount(cats[c]);
            if (n == 0) continue;
            int ci = int(c);
            m.link(cats[c].name, g_catMenu, util::fmt("%d vehicles. Select one to spawn it.", n), [ci] {
                 g_cat = ci;
                 ui::get(g_catMenu).filter.clear();
             })
                .val([n] { return util::fmt("%d", n); });
        }
        m.toggle("Show Rejected Models", &g_showRejected, "Also list names the game rejected (for research: they can't spawn).", [] { ui::refresh(); })
            .info("Models Checked", "Vehicles are checked in the background against the running game.",
                  [] { return util::fmt("%d / %zu", models::checked(models::VEHICLES), models::list(models::VEHICLES).size()); });
    };
    return id;
}

int buildOptions() {
    int id = ui::create("Vehicle Options", "vehicle_options");
    const int speedo = speedometer::buildMenu();
    std::vector<std::string> powers(std::begin(kPowerNames), std::end(kPowerNames));
    ui::get(id)
        .link("Speedometer", speedo, "Your vehicle's speed on screen: units, position, peak speed and an accuracy check.")
        .val([] { return std::string(speedometer::enabled() ? "On" : "Off"); })
        .action("Instant Repair", "Fix engine, body and fuel tank, and wash it.", [] {
            Vehicle v = needVehicle();
            if (v.valid()) { repair(v); util::notify("Vehicle repaired"); }
        })
        .action("Fix Tyres", "Repair every tyre.", [] {
            Vehicle v = needVehicle();
            if (v.valid()) for (int t = 0; t < 8; ++t) VEHICLE::SET_VEHICLE_TYRE_FIXED(v, t);
        })
        .toggle("Auto Repair", &g_autoRepair, "Keep the vehicle you're in fully repaired.")
        .toggle("Indestructible", &g_god, "Your vehicle can't be damaged and its tyres can't burst.", [] {
            Vehicle v = game::vehicle();
            if (!g_god && v.valid()) {
                ENTITY::SET_ENTITY_INVINCIBLE(v, FALSE);
                VEHICLE::SET_VEHICLE_CAN_BE_VISIBLY_DAMAGED(v, TRUE);
                VEHICLE::SET_VEHICLE_TYRES_CAN_BURST(v, TRUE);
            }
        })
        .list("Engine Power", &g_power, powers, "Engine power multiplier, held every frame while you drive.", [] {
            Vehicle v = game::vehicle();
            if (g_power == 0 && v.valid()) VEHICLE::SET_VEHICLE_CHEAT_POWER_INCREASE(v, 1.0f);
        })
        .integer("Top Speed Boost", &g_topSpeed, 0, 100, 5, "+%d%%",
                 "Raises the top speed by this percentage, in every vehicle you get into (checked in game with the "
                 "Speedometer's peak speed).", [] {
            Vehicle v = game::vehicle();
            if (v.valid()) VEHICLE::MODIFY_VEHICLE_TOP_SPEED(v, float(g_topSpeed));
        })
        .action("Max Performance", "Engine x5, +40% top speed, indestructible, repaired.", [] {
            Vehicle v = needVehicle();
            if (!v.valid()) return;
            g_power = 4;
            g_topSpeed = 40;
            g_god = true;
            repair(v);
            VEHICLE::MODIFY_VEHICLE_TOP_SPEED(v, 40.f);
            util::notify("Max performance");
        })
        .action("Speed Boost", "Adds 15 m/s in the direction you're facing.", [] {
            Vehicle v = needVehicle();
            if (v.valid()) VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, ENTITY::GET_ENTITY_SPEED(v) + 15.f, FALSE);
        })
        .action("Stop", "Brings the vehicle to a dead stop.", [] {
            Vehicle v = needVehicle();
            if (v.valid()) VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, 0.f, FALSE);
        })
        .action("Flip Upright", "Puts the vehicle back on its wheels.", [] {
            Vehicle v = needVehicle();
            if (!v.valid()) return;
            Vector3 r = ENTITY::GET_ENTITY_ROTATION(v, 2);
            ENTITY::SET_ENTITY_ROTATION(v, game::vec(0, 0, r.z), 2, TRUE);
        })
        .action("Delete Current Vehicle", "Removes the vehicle you're in (you're put on foot first).", [] {
            Vehicle v = needVehicle();
            if (!v.valid()) return;
            TASK::CLEAR_PED_TASKS_IMMEDIATELY(game::me(), FALSE, FALSE);
            util::notify(game::deleteEntity(v) ? "Vehicle deleted" : "Couldn't delete the vehicle");
        })
        // ---- Paint and parts: N/A. They go through the mod shop's own script (item database), see the Apply Custom Paint text. ----
        .integer("Primary Red", &g_rgb[0], 0, 255, 5, "%d", "Custom primary colour (red).").na()
        .integer("Primary Green", &g_rgb[1], 0, 255, 5, "%d", "Custom primary colour (green).").na()
        .integer("Primary Blue", &g_rgb[2], 0, 255, 5, "%d", "Custom primary colour (blue).").na()
        .integer("Secondary Red", &g_rgb[3], 0, 255, 5, "%d", "Custom secondary colour (red).").na()
        .integer("Secondary Green", &g_rgb[4], 0, 255, 5, "%d", "Custom secondary colour (green).").na()
        .integer("Secondary Blue", &g_rgb[5], 0, 255, 5, "%d", "Custom secondary colour (blue).").na()
        .action("Apply Custom Paint",
                "Not possible yet: GTA VI 1.0.2.1 has no GTA V-style colour setter. Paint and parts are item-database items "
                "that the mod shop's own script fits, and the game ignores the calls from a plugin outside the shop.",
                {}).na()
        .action("Upgrade Parts (Engine, Brakes, Gearbox)",
                "Not possible yet: parts are fitted by the mod shop's own script, and the fit / remove calls do nothing "
                "outside it (checked in 1.0.2.1). Engine Power and Top Speed Boost above are the performance options "
                "that work.",
                {}).na();
    return id;
}

void tick(double now) {
    vtrackers::tick(now);
    // A vehicle that sinks through the ground in its first second is put back where it was made, once.
    for (size_t i = 0; i < g_watch.size();) {
        Watch& w = g_watch[i];
        bool done = now > w.until || !game::exists(w.v);
        if (!done) {
            const Vector3 at = game::coords(w.v);
            if (at.z < w.spot.ground - 3.f) {
                game::teleport(w.v, w.spot.pos);
                ENTITY::SET_ENTITY_VELOCITY(w.v, game::vec(0.f, 0.f, 0.f));
                util::log("spawn \"%s\": it sank to z %.1f (ground %.1f): put back at %.1f", w.label.c_str(), at.z, w.spot.ground, w.spot.pos.z);
                done = true;
            }
        }
        if (done) g_watch.erase(g_watch.begin() + long(i));
        else ++i;
    }
    if (now >= g_nextPrune && !g_spawnJob) {  // vehicles the game or Clear Area removed (not while a spawn runs)
        g_nextPrune = now + 2.0;
        prune();
    }
    Vehicle v = game::vehicle();
    if (!v.valid()) return;
    if (g_power > 0) VEHICLE::SET_VEHICLE_CHEAT_POWER_INCREASE(v, kPower[g_power]);
    if (now < g_nextSlow) return;
    g_nextSlow = now + 0.5;
    if (g_god) {
        ENTITY::SET_ENTITY_INVINCIBLE(v, TRUE);
        VEHICLE::SET_VEHICLE_CAN_BE_VISIBLY_DAMAGED(v, FALSE);
        VEHICLE::SET_VEHICLE_TYRES_CAN_BURST(v, FALSE);
    }
    if (g_autoRepair) repair(v);
    static Vehicle s_topApplied;
    if (g_topSpeed > 0 && s_topApplied != v) {
        VEHICLE::MODIFY_VEHICLE_TOP_SPEED(v, float(g_topSpeed));  // once per vehicle you get into
        s_topApplied = v;
    }
}

}  // namespace vehicles
