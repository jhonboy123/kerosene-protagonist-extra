// Kerosene - Vehicle spawner and vehicle options.
//
// Spawning goes through ViceHook's spawnVehicle (the game's async creation task, pinned until it
// completes: tried in game 2026-12-01). Model keys are 64-bit, built from model names
// (util::modelKey), and the list only shows models the game accepts (models::validateSome).
#include "kerosene.h"

namespace vehicles {
namespace {
// ---- spawner state ----
bool g_spawnInside = true, g_despawnPrev = true, g_showRejected = false;
Vehicle g_last;
int g_catMenu = -1, g_searchMenu = -1;
int g_cat = 0;
std::string g_lastName;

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

// label: what to show (the typed text for typed spawns, the pretty name for list entries).
void spawn(uint64_t key, const std::string& label) {
    jobs::post(("Spawning " + label).c_str(), [key, label] {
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
        // models that were already loaded, and the SDK's spawnVehicle doesn't request one itself.
        const bool loaded = game::loadModel(key, 5000);
        util::log("spawn \"%s\": model loaded %d", label.c_str(), loaded);
        Vehicle old = g_last;
        const bool inside = g_spawnInside;
        // 5 m ahead and slightly up (ViceHook's console spawns 3 m ahead), never inside the player.
        Vector3 pos = game::offset(p, 0.f, 5.0f, 0.5f);
        float heading = game::heading(p);  // radians, as the spawn call expects
        Vehicle v;
        bool ok = game::createVehicle(key, pos, heading, &v);
        if (!ok) {
            util::log("spawn \"%s\": first attempt failed, retrying once", label.c_str());
            WAIT(250);
            game::loadModel(key, 2000);
            ok = game::createVehicle(key, pos, heading, &v);
        }
        game::releaseModel(key);
        if (!ok) {
            util::notify("Couldn't spawn %s (ViceHook.log has the reason)", label.c_str());
            return;
        }
        if (inside) PED::SET_PED_INTO_VEHICLE(game::me(), v, -1);
        if (g_despawnPrev && game::exists(old) && old != v) {
            // Never pull a car out from under the player: only when they're not in it any more.
            if (game::vehicle() != old) game::deleteEntity(old);
        }
        g_last = v;
        g_lastName = label;
        util::notify("Spawned %s", label.c_str());
    });
}

// Puts the model of the vehicle you're in at the end of vehicles.txt under "Captured", with its exact key.
void captureCurrent() {
    Vehicle v = game::vehicle();
    if (!v.valid()) return util::notify("Get in the vehicle you want to add first");
    uint64_t key = game::modelOf(v);
    const models::Model* known = models::find(models::VEHICLES, key);
    std::string name = known ? known->name : util::fmt("0x%016llX", (unsigned long long)key);
    std::string line = util::fmt("Captured|%s|0x%016llX\n", name.c_str(), (unsigned long long)key);
    std::wstring path = util::dataDir() + L"vehicles.txt";
    FILE* f = _wfopen(path.c_str(), L"ab");
    if (!f) return util::notify("Couldn't open vehicles.txt to add it");
    fwrite(line.data(), 1, line.size(), f);
    fclose(f);
    models::load();
    util::log("captured vehicle model %s (0x%016llX)", name.c_str(), (unsigned long long)key);
    util::notify("Added %s (0x%016llX) under Captured", name.c_str(), (unsigned long long)key);
    ui::refresh();
}

void addModelItems(ui::Menu& menu, const std::vector<int>& idx, const std::string& filter) {
    auto& all = models::list(models::VEHICLES);
    std::string f = util::lower(filter);
    std::vector<uint64_t> seen;
    for (int i : idx) {
        const models::Model& m = all[size_t(i)];
        if (!shown(m)) continue;
        if (!f.empty() && util::lower(m.name).find(f) == std::string::npos &&
            util::lower(models::prettyName(m.name)).find(f) == std::string::npos)
            continue;
        if (std::find(seen.begin(), seen.end(), m.key) != seen.end()) continue;
        seen.push_back(m.key);
        uint64_t key = m.key;
        std::string pretty = models::prettyName(m.name);
        menu.action(pretty, modelDesc(m), [key, pretty] { spawn(key, pretty); });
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
        m.toggle("Spawn Inside", &g_spawnInside, "Seat you in the driver's seat as soon as it spawns. Off: it appears 6 m in front of you.")
            .toggle("Despawn Previous", &g_despawnPrev, "Delete the last vehicle you spawned when you spawn the next one (never while you're sitting in it).")
            .action("Delete Last Spawned", "Remove the last vehicle you spawned.", [] {
                if (!game::exists(g_last)) return util::notify("Nothing to delete");
                if (game::vehicle() == g_last) TASK::CLEAR_PED_TASKS_IMMEDIATELY(game::me(), FALSE, FALSE);
                util::notify(game::deleteEntity(g_last) ? "Deleted %s" : "Couldn't delete %s", g_lastName.c_str());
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
                    "model key is saved to vehicles.txt under Captured, so you can spawn it any time.", [] { captureCurrent(); });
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
