// Kerosene - shared declarations for modules that still use the hook directly (core.h + the hook + game).
//
// Layout
//   util.cpp       strings, hashing (joaat, 64-bit model keys), paths, ini files, logging, notifications
//   game.cpp       the game: player, entities, 64-bit model natives, deletion, nearby scan, projection
//   jobs.cpp       a second script fiber that runs slow work (spawning, model loads) off the UI fiber
//   models.cpp     vehicle / ped model lists (data\vehicles.txt, data\peds.txt), validated in game
//   ui.cpp         theme, drawing, menu engine, input, text entry
//   player.cpp     Player
//   vehicles.cpp   Vehicle spawner + Vehicle options
//   peds.cpp       Peds: spawner, model changer, story characters (clothing is wardrobe.cpp)
//   npc.cpp        NPC inspector (director mode)
//   world.cpp      World, Time & Weather, Mission
//   freecam.cpp    Detached freecam, Ghost observer
//   noclip.cpp     Noclip (on foot and in vehicles)
//   firstperson.cpp First Person: the game's own first-person view (build 1.0.2.1)
//   weapons.cpp    Weapons: loadouts (presets, your own, a builder), give one, ammo, gun modes
//   carry.cpp      Weapon carry classes and limits (build 1.0.2.1)
//   bookmarks.cpp  Coordinate bookmarks, waypoint, undo last teleport
//   locations.cpp  1,400+ named places to teleport to (locations.txt)
//   bodyguards.cpp Bodyguards (on the engine: core.h + engine.h, no hook code)
//   speedometer.cpp Speedometer (on the engine)
//   visuals.cpp    Visuals: ESP, waypoint marker, crosshair, radar, info panel (on the engine)
//   engine_vicehook.cpp  engine.h on ViceHook; builds/ holds per-build numbers (see ENGINE.md)
//   settings.cpp   Menu settings, diagnostics, about
//   main.cpp       DllMain, the two script fibers, the frame loop
#pragma once

#include "core.h"
#include "natives.h"  // ViceHook SDK: includes main.h, types.h, nativecaller.h

// Between the hook's types and the engine's: the same bytes, so a straight copy.
static_assert(sizeof(engine::Handle) == sizeof(Entity), "engine::Handle mirrors the hook's entity reference");
inline engine::Handle toHandle(const Entity& e) { return engine::Handle{e.a, e.b}; }
inline Entity toEntity(const engine::Handle& h) {
    Entity e;
    e.a = h.a;
    e.b = h.b;
    return e;
}
inline engine::Vec3 toVec3(const Vector3& v) { return engine::Vec3{v.x, v.y, v.z}; }
inline Vector3 toVector3(const engine::Vec3& v) {
    Vector3 r;
    r.x = v.x;
    r.y = v.y;
    r.z = v.z;
    return r;
}

// ============================================================================================
//  game
// ============================================================================================
namespace inputMode { void draw(double now); }
namespace physique {
enum class Axis { Fat, Muscle };
int buildMenu(Axis axis);
void change(Axis axis, int level);
uint64_t luciaFitnessShape(uint64_t original, int muscle, int fat);
std::vector<int> luciaLevels(uint64_t original, Axis axis, int other);
void inspect();
}

namespace game {
Ped me();
int player();
Vehicle vehicle();         // the vehicle the player is using, or none
Ped storyPed(uint32_t hash);  // worker fiber; resolve the named character and wait for streaming
Entity mover();            // the vehicle when driving, else the player
bool exists(const Entity& e);
bool isPed(const Entity& e);
Vector3 coords(const Entity& e);
float heading(const Entity& e);               // radians in GTA VI
Vector3 offset(const Entity& e, float x, float y, float z);
void teleport(const Entity& e, Vector3 p);
float dist(Vector3 a, Vector3 b);
Vector3 vec(float x, float y, float z);

uint64_t modelOf(const Entity& e);            // full 64-bit key (the SDK wrapper drops the high half)
bool modelIsPed(uint64_t key);
bool modelIsVehicle(uint64_t key);
bool modelIsBoat(uint64_t key);
bool modelValid(uint64_t key);
bool loadModel(uint64_t key, int timeoutMs);  // waits: worker fiber only
void releaseModel(uint64_t key);
bool setPlayerModel(uint64_t key);            // waits: worker fiber only (creates the ped, takes control)
bool setPlayerModel(uint64_t key, const std::function<bool(Ped)>& prepareOutfit);
bool restoreOriginal();                       // waits: back to your story character
bool restoreBorrowed();
// Despawn and spawn a story character again so the ped is built from the wardrobe.
// If you are that character, control, position and seat come back to the new ped.
// Waits: worker fiber only.
bool rebuildStoryCharacter(uint32_t charHash);
bool transformed();                           // you're controlling a ped Kerosene made
Ped basePed();                                // your story character, even while you're another ped
uint32_t originalCharacter();                 // its persistent-character hash when known (0 if not)
void transformTick(double now);               // UI fiber, every frame: visibility, hidden original, death

bool deleteEntity(Entity& e);                 // mission entity + DELETE_*; true if it is gone
bool spawnedByKerosene(const Entity& e);      // made by createPed / createVehicle this session (World's Clear Area clears these)
bool createVehicle(uint64_t key, Vector3 pos, float heading, Vehicle* out);  // worker fiber only (waits)
bool createPed(uint64_t key, Vector3 pos, float heading, Ped* out);          // worker fiber only (waits)
bool groundZ(Vector3 at, float* z);
Entity aimedEntity();                          // what the player is free-aiming at
void trackAim(double now);                     // every frame: remembers the last live ped you aimed at
Ped recentAimedPed(double maxAge);             // the ped you're aiming at, or aimed at within maxAge seconds
std::vector<Ped> nearbyPeds(float radius, int max);
std::vector<Vehicle> nearbyVehicles(float radius, int max);
std::vector<Ped> pedsNear(const Ped& who, int max);           // that ped's own nearby list (not you, no players)
std::vector<Vehicle> vehiclesNear(const Ped& who, int max);   // the vehicles in that ped's nearby list (not yours)

// Camera maths. Rotation units of the camera natives are found out in game (see game.cpp).
bool worldToScreen(Vector3 w, float* sx, float* sy);
bool rotIsDegrees();                           // best current knowledge
void learnRotationUnits();                     // call each frame while the gameplay camera renders
Vector3 rotToDir(Vector3 rot);                 // forward vector of a camera rotation (order 2)

bool nativeOk(uint64_t id);                    // nativeExists, cached
void giveWeaponSet(const Ped& p, int index);   // the game's cheat loadouts (synchronous)
extern const char* const kWeaponSetNames[];
extern const int kWeaponSetCount;
}  // namespace game

namespace storySkin {
uint64_t appearance(Ped actor);
bool femaleAppearance(Ped actor, uint64_t model);  // worker fiber: may resolve a resumed appearance
bool active(Ped actor);
const char* lastError();
void wardrobeChanged(Ped actor);
uint32_t ownerOf(Ped actor);
bool choose(uint32_t owner, Ped actor, uint64_t model, const std::function<bool(Ped)>& prepare);
bool restore();
bool hasLuciaSkin();
void tick(double now);
}
namespace mandy {
void loadLegacy();
void tick(double now);
bool handOverLucia(Ped actor);
}
namespace protagonist {
int activeBody();
int fitnessLevel(int body,physique::Axis axis);
std::vector<int> fitnessOptions(int body,physique::Axis axis);
void changeFitness(int body,physique::Axis axis,int level);
int buildMenu();
void tick(double now);
bool inUse();
}

// ============================================================================================
//  feature modules: each builds its menu and runs per-frame work
// ============================================================================================
namespace player {
struct State {
    bool god = false, invisible = false, freeze = false, policeIgnore = false, everyoneIgnore = false;
    bool neverWanted = false, noRagdoll = false, stamina = false, infiniteFocus = false;
    float runSpeed = 1.0f;
    int wanted = 0;
};
void clearWantedOnce();
void bringOtherProtagonist();
void runBoost(const Ped& p, float mult);  // Run Speed, every frame
State& state();
void applyOffs(const State& before);  // switch off, once, what was on in `before` but is off now
bool walletRecord(uint64_t guid[2], uint32_t* qty);  // story wallet (read only): its GUID and the cash it holds
int buildMenu(int nsfwMenu);
void tick(double now);
void reset();
}  // namespace player
// Story-mode cash through the game's own inventory code (wallet.cpp). Build 1.0.2.1 only: every call is
// signature-checked and guarded, and a fault switches it off for the session.
namespace wallet {
enum class Result { Ok, Unsupported, NoPlayer, NotReady, NoCashItem, Invalid, AtLimit, Faulted };
enum class Bucket { Wallet, Bank, Stash };  // the game's three money containers; BuckMe is one of Bank / Stash (research\cash\NOTES.md)
constexpr int64_t kBuckMeCap = 999999999;  // the most Kerosene puts in BuckMe (VISE's cap; the game's own account limits only apply to deposits)
constexpr int64_t kWalletCap = 20000;       // pocket cash is capped by the game at $20,000 per character; above it, shops reject purchases
const char* text(Result r);
bool supported(std::string* why = nullptr);
Result readBucket(Bucket bucket, int64_t* quantity, int* stacks = nullptr);  // the first stack's quantity (BuckMe = the first Bank stack) and how many stacks there are
Result balances(int64_t out[4]);  // the game's own getters: cash, bank, stash, total (for diagnosis)
Result read(int64_t* cash);                                              // the game's own cash getter
// Wallet: capped at kWalletCap (a larger amount is cut to it). Bank (BuckMe): the game's whole bank balance, up to kBuckMeCap; Set lowers other bank stacks (savings) if needed.
// Stash: the item's own quantity.
Result add(int64_t amount, int64_t* before = nullptr, int64_t* after = nullptr, Bucket bucket = Bucket::Wallet);  // amount > 0
Result set(int64_t value, int64_t* before = nullptr, int64_t* after = nullptr, Bucket bucket = Bucket::Wallet);   // value >= 1 (an emptied item may be removed)
}  // namespace wallet
// Vehicle mod parts read through the game's own code (vehmods.cpp): research for the lab command `vmod`.
namespace vmods {
struct Info { uint64_t entity = 0, vehicle = 0; uint32_t ecs = 0; uint64_t comp = 0, compC1E = 0; };
bool inspect(const Entity& veh, Info* out);                       // false off build 1.0.2.1
bool slot(const Info& info, uint32_t slotHash, uint32_t* out);    // the item fitted in a slot (0: none); false without a mod component
uint32_t kit(const Info& info);                                   // its mod kit (fittedModKitHash), 0 if unknown
}  // namespace vmods
// Vehicle presets (vehpresets.cpp, 0.9.2): a police / taxi / news car is the plain model with one of the game's
// police (taxi, news) presets applied, which puts it on that kit with its parts and livery.
namespace vpresets {
struct Setup {
    std::string name;                 // what the menu calls it ("Police Lowline")
    uint32_t preset = 0;              // the preset to apply
    std::vector<uint32_t> presets;    // or the next of these each spawn (a model's police presets, or a captured car's kit)
    std::vector<uint32_t> items;      // a captured car's parts: the one of `presets` that gives these is used
    bool empty() const { return !preset && presets.empty(); }
};
bool supported();
std::vector<uint32_t> possible(const Vehicle& v);   // the presets of the car's current kit
std::vector<uint32_t> items(const Vehicle& v);      // the parts fitted now
bool apply(const Vehicle& v, uint32_t preset);
uint32_t kitOf(const Vehicle& v);                   // its mod kit (logs), 0 if unknown
uint32_t matchParts(const Vehicle& v, const std::vector<uint32_t>& candidates, const std::vector<uint32_t>& parts);  // applies each in turn
std::string encode(const Setup& s);                 // vehicles.txt's 4th column
Setup decode(const std::string& text);
}  // namespace vpresets
// No trackers on spawned vehicles (trackers.cpp, 0.9.2): a tracker is a part from the car's factory preset. Every
// vehicle Kerosene makes is watched: the tracker is taken off with the game's own remove-part native and checked; a
// plain spawn that keeps it is put on one of its model's tracker-free presets. Non-blocking: UI fiber (vehicles::tick).
namespace vtrackers {
struct Look { bool known = false, fromItems = false; uint32_t item = 0; };  // known: the slot could be read (or a tracker was seen); item: 0 none
Look look(const Vehicle& v);
// fixedVersion: a police / captured version (its preset is kept: only the remove call). loud: notify how it went.
void watch(const Vehicle& v, bool fixedVersion, const std::string& label = std::string(), bool loud = false);
void tick(double now);
bool& enabled();                          // Vehicle Spawner > No Trackers (on by default)
std::string status(const Vehicle& v);     // "None", "Fitted", "?" (can't be read), "" (no vehicle)
}  // namespace vtrackers
namespace vehicles {
int buildSpawner();
int buildOptions();
void tick(double now);
float baseHeight(const Entity& v);
}
namespace peds {
int buildMenu(int wardrobeMenu);
void tick();
void spawnNamed(const std::string& nameOrKey,bool testOnly=false);  // the Ped Spawner path: model name or 0x key
// The same ped in another outfit: the model whose name differs only in its trailing number
// (a_m_m_beach_00 -> a_m_m_beach_01). dir +1 / -1. Only models the game accepts are returned.
bool outfitVariant(uint64_t key, int dir, uint64_t* out, std::string* outName);
std::string nameOf(uint64_t key);  // model name if it's in the lists, else "0x..."
}  // namespace peds
namespace npc       { int buildMenu(); void tick(double now); void drawHud(); void reset(); }
namespace world     { int buildWorld(); int buildTime(); int buildMission(); void tick(double now); void reset(); void labArea(float r, uint32_t flags); }
namespace freecam {
int buildMenu();
void tick(double now, float dt);
void drawHud();
bool active();
void setActive(bool on);
void ghost(bool on);
bool ghostOn();
bool position(Vector3* out);  // camera position while active
void recoverAfterReload();
}  // namespace freecam
// Noclip: fly you (or the vehicle you're in) through everything; really moves you (noclip.cpp).
namespace noclip {
void toggleRow(ui::Menu& m);  // Noclip, Noclip Speed, Noclip Transparency rows (Player menu)
void tick(double now, float dt);
void drawHud();
bool active();
void setActive(bool on);
void off();                   // switch off at once
void recoverAfterReload();
}  // namespace noclip
// First Person: the game's own first-person view (firstperson.cpp). Build 1.0.2.1 only, checked and guarded.
namespace firstperson {
bool supported(std::string* why = nullptr);
bool on();
void set(bool want);
int mode();                     // the game's current view: 0 third person, 2 first person, -1 unknown
std::string status();
void rows(ui::Menu& m);         // First Person, First Person In Vehicles, First Person View (Player menu)
void tick(double now);
void off();                     // switch off and put the game's camera back
void shutdown();                // DllMain detach: put the game back, nothing else
void lab(const std::string& sub);
}  // namespace firstperson
// Named places in Leonida from locations.txt: search, region, category, nearest; teleport, fix and calibrate (locations.cpp).
namespace locations {
void load();
int buildMenu();
int menuId();
}  // namespace locations
namespace bookmarks {
int buildMenu();
void load();
void rememberSpot();  // call right before a teleport of the player: Undo Last Teleport comes back here
void undo();          // Undo Last Teleport
void forgetLastSpot();  // the teleport didn't happen after all (you were put back): drop its undo entry
}  // namespace bookmarks
// Teleports that land you safely (teleport.cpp): you're held still while the spot's collision streams in, put on the
// ground (or the water surface), and watched for a moment in case you sink through. Everything that crosses the map
// goes through here: Locations, Teleport to Waypoint, bookmarks, Go to Coordinates, Undo Last Teleport.
namespace teleport {
enum class Mode {
    Ground,  // find the ground under to.x, to.y (to.z, when above 1, is a hint of the height there)
    Exact,   // go to exactly `to` (a spot you stood on): held there until its collision has loaded
};
struct Request {
    Vector3 to{};
    Mode mode = Mode::Ground;
    std::string label;          // "Teleported to <label>"
    bool heading = false;       // face headingRad on arrival
    float headingRad = 0.f;
    bool remember = true;       // Undo Last Teleport comes back to where you were
    bool quiet = false;         // no "Teleported to" notification (the log line is still written)
};
struct Result {
    bool ok = false;     // landed (false: nothing solid there, you were put back where you started)
    bool water = false;  // on a water surface
    float ground = 0.f;  // the ground found (Exact: the spot's height)
    float z = 0.f;       // where the entity was put
    int ms = 0;          // how long finding the ground took
};
bool go(const Request& r);  // posts the job; false (and says why) when it can't start
Result land(Request r);     // the job itself: worker fiber only (waits). lab tpcheck uses it directly
bool busy();
void tick(double now);      // UI fiber, every frame: the watch after a landing
}  // namespace teleport
// Hook-side callers (game.cpp, peds.cpp) pass the hook's entity type.
namespace bodyguards {
inline bool isBodyguard(const Entity& e) { return isBodyguard(toHandle(e)); }
}  // namespace bodyguards
namespace settingsm { int buildMenu(); void load(); void save(); }
namespace selftest  { void tick(double now); }
namespace lab       { void tick(double now); }
namespace anims     { int buildMenu(); }  // scenario animations (animations.cpp)
namespace weapons  {
int buildMenu();
void tick(double now);
std::string inventory(const Ped& p);
void testImpact(int mode);
std::string giveWithFit(uint32_t weapon, int mode);  // lab wfit: one give with an explicit landing mode (0 keep, 1 swap, 2 store)
std::string loadoutState();                         // lab loadout: what you carry, by kind and carry class
std::string carryState(const std::string& arg);     // lab carry [on|off]
}
// Weapon carry limits and classes (carry.cpp): the game's 2 long guns / 2 handguns / 1 melee. Raising the limits is lab research only.
namespace carry {
constexpr int kMost = 50;  // the game's own ceiling for long guns and handguns
struct Limits { int inventory = 0, longGuns = 0, handguns = 0, third = 0; };
bool supported(std::string* why = nullptr);
bool read(const Ped& p, Limits* out);        // false: not build 1.0.2.1, not a character inventory, or no player
int weaponClass(uint32_t weapon);            // the game's carry class: 3 long gun, 2 handgun, 1 one-of-a-kind (melee), 0 not limited; -1 unknown
bool raise(const Ped& p, int to = kMost);    // only ever raises; true when all three are at least `to`
bool restore(const Ped& p);                  // back to 2 / 2 / 1 with plain writes (nothing carried is taken away)
}  // developer command file (lab.cpp)
// Clothing, hair and cosmetics of the story characters, through their inventory (wardrobe.cpp).
namespace wardrobe {
struct Owned { uint32_t item = 0, slot = 0; bool worn = false; uint64_t guid[2] = {}; };
struct Contents { int inv = -1; uint32_t characterSlot = 0; int male = -1; uint64_t wardrobe[2] = {}; std::vector<Owned> items; };
int inventoryOf(const Ped& p);                                        // -1: not a story character
bool load(const Ped& p, Contents* out, std::string* why, int who = -1); // what a story character owns and wears (who: 1 Jason, 0 Lucia)
int equip(int inv, const uint64_t guid[2], bool on, uint32_t reason = 0);                  // put on / take off an owned item
int buildNsfwMenu();
int buildMenu(int nsfwMenu);
void tick(double now);
void testWear(uint32_t id, bool on = true);  // lab: the menu's wear path
void testTakeAll();
void diagnostic(const std::string& command, uint32_t id = 0, uint32_t variant = 0);
}
// Entity creation: Kerosene's own path (finds the game's TLS slot itself), then ViceHook's spawn* as fallback.
namespace vspawn {
bool requestLucia();
bool vehicle(uint64_t key, Vector3 pos, float heading, Vehicle* out, std::string* why);
bool ped(uint64_t key, Vector3 pos, float heading, Ped* out, std::string* why);
bool cloneCompanion(Ped source, Ped* out, std::string* why);
bool giveItem(const Ped& p, uint32_t item, int count, std::string* why);
bool giveItemRaw(const Ped& p, uint32_t item, uint64_t c3, uint64_t c4, uint64_t c5, std::string* why);              // waits: worker fiber only
bool wearCollection(Ped ped, uint32_t collection, bool& unfinished);
bool wearCollection(Ped ped, uint32_t collection, bool& unfinished, const std::function<bool()>& stillCurrent);
int slot();
}
