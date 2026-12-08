// Kerosene - Player.
//
// Every option here uses the natives and the re-apply rhythm ViceMenu ships with (tried in game on
// 2026-11-30): the game's own scripts set these states back, so toggles are re-applied every 500 ms
// (move rate every frame) and switching one off applies the "off" value once.
#include "kerosene.h"

namespace player {
namespace {
State S;
double g_nextSlow = 0;
int g_savedMaxWanted = -1;

// These hashes name the temperament records. The persistent ped hashes are different.
constexpr uint32_t kJasonProfile = 0x257E5BACu, kLuciaProfile = 0x2FE5AF54u;
struct ProfileChoice { const char* name; float score; int tier; int condition; };
constexpr ProfileChoice kProfiles[] = {
    {"Professional", 4.f, 7, 0}, {"Hardened", -25.f, 5, 0}, {"Violent", -65.f, 4, 0},
    {"Psycho", -100.f, 2, 0}, {"Irredeemable", -100.f, 2, 3}
};
int g_profileChoice = 0;
int profileTier(uint32_t ch) { return vh::invoke<int>(0x6FD083FFCF8D1155ull, ch); }
int profileCondition(uint32_t ch) { return vh::invoke<int>(0x8E7E5529D775CC9Full, ch); }
std::string profileName(uint32_t ch) {
    if (profileCondition(ch) == 3) return "Irredeemable";
    const int tier = profileTier(ch);
    for (const auto& entry : kProfiles) if (tier == entry.tier) return entry.name;
    return util::fmt("Tier %d", tier);
}
uint32_t activeProfile() { return vh::invoke<uint32_t>(0x726FFB7950D1EB82ull); }
const char* profileOwner(uint32_t ch) { return ch == kJasonProfile ? "Jason" : "Lucia"; }
void writeProfile(uint32_t ch, float score, int condition) {
    vh::invoke<void>(0x4FA3A918D3A62600ull, ch, score);
    vh::invoke<void>(0xB99BA0E3611EFFBBull, ch, condition);
}
void applyProfile() {
    const uint32_t ch = activeProfile();
    if (ch != kJasonProfile && ch != kLuciaProfile) return util::notify("No active story protagonist");
    const auto& choice = kProfiles[g_profileChoice];
    const auto oldScore = vh::invoke<float>(0xDBC5FD94E329B1B7ull, ch);
    const int oldCondition = profileCondition(ch);
    writeProfile(ch, choice.score, choice.condition);
    if (profileTier(ch) != choice.tier || profileCondition(ch) != choice.condition) {
        writeProfile(ch, oldScore, oldCondition);
        return util::notify("The game did not accept the requested profile");
    }
    util::notify("%s: %s", profileOwner(ch), choice.name);
}

void heal() {
    Ped p = game::me();
    ENTITY::SET_ENTITY_HEALTH(p, ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE), Entity{}, FALSE, FALSE);
    for (int i = 0; i < 6; ++i) {  // the six per-ped vitals {current, max}
        float mx = PED::VI_GET_PED_VITAL_MAX(p, i);
        if (mx > 0) PED::VI_SET_PED_VITAL(p, mx, i);
    }
}

void setWanted(int level) {
    Ped p = game::me();
    PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
    if (level > 0) PLAYER::VI_RAISE_PLAYER_WANTED_LEVEL(p, level);  // only raises, hence the clear first
}

void clearWanted() {
    jobs::post("Clearing wanted level", [] {
        const Ped ped = game::me();
        if (!game::exists(ped)) return util::notify("Player unavailable");
        const int before = PLAYER::GET_PLAYER_WANTED_LEVEL(ped);
        int stars = before;
        int score = LAW::GET_WANTED_SCORE(ped);
        for (int i = 0; i < 3; ++i) {
            if (game::me() != ped) return util::notify("Player changed during wanted check");
            PLAYER::CLEAR_PLAYER_WANTED_LEVEL(ped);
            PLAYER::VI_RAISE_PLAYER_WANTED_LEVEL(ped, 0);
            WAIT(650);
            if (game::me() != ped) return util::notify("Player changed during wanted check");
            stars = PLAYER::GET_PLAYER_WANTED_LEVEL(ped);
            score = LAW::GET_WANTED_SCORE(ped);
            if (stars == 0 && score == 0) break;
        }
        util::log("clear wanted: %d -> %d stars, score %d", before, stars, score);
        if (stars || score) util::notify("Pursuit still active: %d stars, score %d", stars, score);
        else util::notify(before ? "Wanted level cleared (%d -> 0)" : "No active wanted stars", before);
    });
}
void neverWantedChanged() {
    Ped p = game::me();
    if (S.neverWanted) {
        g_savedMaxWanted = PLAYER::GET_MAX_WANTED_LEVEL();
        PLAYER::SET_MAX_WANTED_LEVEL(0);
        PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
    } else {
        PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, FALSE);
        PLAYER::SET_MAX_WANTED_LEVEL(g_savedMaxWanted > 0 ? g_savedMaxWanted : 5);
    }
}
}  // namespace

void clearWantedOnce() { clearWanted(); }

namespace {
constexpr uint32_t kJasonPed = 0x072B3FF4u, kLuciaPed = 0xD058819Fu;
Ped g_standIn{};
uint32_t g_standInOwner = 0;
bool g_companionRead = false;

void saveCompanion() {
    util::Ini ini;
    const auto path = util::dataDir() + L"state.ini";
    ini.load(path);
    ini.set("summoned_companion", g_standIn.valid() ? util::fmt("%lu %08X %016llX %016llX",
        GetCurrentProcessId(), g_standInOwner, g_standIn.a, g_standIn.b) : "");
    ini.save(path, "Kerosene runtime state (used to recover after a hot reload)");
}
void loadCompanion() {
    if (g_companionRead) return;
    g_companionRead = true;
    util::Ini ini;
    ini.load(util::dataDir() + L"state.ini");
    unsigned long pid = 0;
    unsigned owner = 0;
    unsigned long long a = 0, b = 0;
    if (sscanf_s(ini.get("summoned_companion").c_str(), "%lu %x %llx %llx", &pid, &owner, &a, &b) != 4 ||
        pid != GetCurrentProcessId() || (owner != kJasonPed && owner != kLuciaPed)) return;
    Ped p{}; p.a = a; p.b = b;
    if (game::isPed(p)) { g_standIn = p; g_standInOwner = owner; }
}
Ped existingStoryPed(uint32_t hash) {
    const Entity pc = PERSCHAR::VI_GET_PERSISTENT_CHARACTER(hash);
    return pc.valid() ? PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc) : Ped{};
}
void dismissStandIn() {
    if (!g_standIn.valid()) return;
    if (game::isPed(g_standIn) && g_standIn != game::me() &&
        g_standIn != existingStoryPed(kLuciaPed) && g_standIn != existingStoryPed(kJasonPed)) {
        if (!game::deleteEntity(g_standIn)) return;
    }
    g_standIn = {}; g_standInOwner = 0;
    saveCompanion();
}
void maintainCompanion() {
    loadCompanion();
    if (!g_standIn.valid()) return;
    const auto partner = existingStoryPed(g_standInOwner);
    if (!game::exists(g_standIn) || ENTITY::IS_ENTITY_DEAD(g_standIn) ||
        (game::exists(partner) && ENTITY::IS_ENTITY_VISIBLE(partner)) ||
        (g_standInOwner == kJasonPed && activeProfile() == kJasonProfile) ||
        (g_standInOwner == kLuciaPed && activeProfile() == kLuciaProfile)) dismissStandIn();
}
int freePassengerSeat(Vehicle v) {
    if (!game::exists(v)) return -1;
    const int count = std::min(16, VEHICLE::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(v));
    for (int i = 0; i < count; ++i) if (VEHICLE::IS_VEHICLE_SEAT_FREE(v, i)) return i;
    return -1;
}
bool placeCompanion(Ped p, Ped me, bool temporary) {
    const Vehicle v = game::vehicle();
    if (game::exists(v)) {
        if (PED::GET_VEHICLE_PED_IS_USING(p, FALSE) == v) return true;
        const int seat = freePassengerSeat(v);
        if (seat >= 0 && engine::ped::putInVehicle(toHandle(p), toHandle(v), seat)) return true;
        if (ENTITY::IS_ENTITY_IN_AIR(v) || ENTITY::GET_ENTITY_SPEED(v) > 4.f) return false;
    }
    Vector3 dst = game::offset(me, 1.8f, 2.8f, 0.f), safe{};
    const auto here = game::coords(me);
    if (PATHFIND::GET_SAFE_COORD_FOR_PED(dst, TRUE, reinterpret_cast<Any>(&safe), 0) &&
        game::dist(safe, dst) < 4.f && std::fabs(safe.z - here.z) < 2.f) dst = safe;
    else dst.z = here.z;
    game::teleport(p, dst);
    if (temporary) engine::ped::follow(toHandle(p), toHandle(me), {1.1f, -1.6f, 0.f}, 2.f);
    return true;
}
}  // namespace

void bringOtherProtagonist() {
    jobs::post("Calling the other protagonist", [] {
        const Ped me = game::me();
        const uint32_t current = activeProfile();
        if (!game::exists(me) || (current != kJasonProfile && current != kLuciaProfile))
            return util::notify("Switch to Jason or Lucia first");
        const uint32_t target = current == kJasonProfile ? kLuciaPed : kJasonPed;
        const char* name = current == kJasonProfile ? "Lucia" : "Jason";
        const Ped story = game::storyPed(target);
        if (!game::exists(story) || story == me || game::me() != me)
            return util::notify("%s is unavailable in this scene", name);
        const Vehicle v = game::vehicle();
        const bool real = ENTITY::IS_ENTITY_VISIBLE(story) && !ENTITY::IS_ENTITY_DEAD(story);
        if (game::exists(v) && (!real || PED::GET_VEHICLE_PED_IS_USING(story, FALSE) != v) &&
            freePassengerSeat(v) < 0 && (ENTITY::IS_ENTITY_IN_AIR(v) || ENTITY::GET_ENTITY_SPEED(v) > 4.f))
            return util::notify("Stop or land first, there is no free passenger seat");
        maintainCompanion();
        Ped actor = story;
        if (!real) {
            if (g_standIn.valid() && g_standInOwner != target) dismissStandIn();
            if (!game::exists(g_standIn)) {
                std::string why;
                if (!vspawn::cloneCompanion(story, &actor, &why) || !game::isPed(actor))
                    return util::notify("Could not summon %s: %s", name, why.c_str());
                if (actor == me || actor == story) return util::notify("No separate companion was created");
                g_standIn = actor;
                g_standInOwner = target;
                saveCompanion();
            }
            actor = g_standIn;
            ENTITY::FREEZE_ENTITY_POSITION(actor, FALSE);
            ENTITY::SET_ENTITY_COLLISION(actor, TRUE, TRUE, FALSE);
            ENTITY::SET_ENTITY_VISIBLE(actor, TRUE);
            ENTITY::RESET_ENTITY_ALPHA(actor);
        }
        if (game::me() != me) return util::notify("The active character changed");
        if (!placeCompanion(actor, me, !real)) return util::notify("Stop or land to bring %s alongside", name);
        WAIT(850);
        if (!game::exists(actor) || game::me() != me) return util::notify("The scene changed during the call");
        const bool visible = ENTITY::IS_ENTITY_VISIBLE(actor);
        const float distance = game::dist(game::coords(actor), game::coords(me));
        const auto ride = game::vehicle();
        const bool aboard = game::exists(ride) && PED::GET_VEHICLE_PED_IS_USING(actor, FALSE) == ride;
        util::log("partner: %s %s %llX:%llX visible=%d aboard=%d distance=%.1fm", name, real ? "story" : "companion",
                  actor.a, actor.b, visible, aboard, distance);
        if (!visible || (!aboard && distance > 12.f)) return util::notify("%s did not arrive beside you", name);
        util::notify(real ? "%s is here" : "%s is here as a free-roam companion", name);
    });
}

// Run Speed. Why the old slider did nothing: SET_PED_MOVE_RATE_OVERRIDE drops any value above 1.15 (its handler
// at game+0x4BE35C0 returns early when rate > 1.15f), and Kerosene sent 1.1-3.0. In GTA VI the player's on-foot
// speed comes from the animation (root motion): SET_ENTITY_VELOCITY is overwritten the next frame and warping the
// ped every frame stops it dead. What does move a sprinting player is a small relative forward force of type 1
// (measured in game 2026-12-02: sprint peak 7.0 m/s -> 7.5 m/s at 0.6, 7.8 m/s at 1.0; a type-0 push of 3.0 flung
// the player 230 m, so pushes are kept small and stop in the air or above the target speed).
// So: the move rate goes to min(mult, 1.15) and a proportional push holds about mult x the normal speed, up to
// what the engine allows (roughly +15-20%).
void runBoost(const Ped& p, float mult) {
    PED::SET_PED_MOVE_RATE_OVERRIDE(p, std::min(mult, 1.15f));
    if (mult <= 1.001f) return;
    if (!PED::IS_PED_ON_FOOT(p) || ENTITY::IS_ENTITY_IN_AIR(p) || PED::IS_PED_RAGDOLL(p) || PED::IS_PED_SWIMMING(p) ||
        PED::IS_PED_CLIMBING(p) || PED::IS_PED_FALLING(p))
        return;
    const float base = TASK::IS_PED_SPRINTING(p) ? 7.0f : TASK::IS_PED_RUNNING(p) ? 4.5f : TASK::IS_PED_WALKING(p) ? 1.6f : 0.f;
    if (base <= 0.f) return;
    const float hs = ENTITY::GET_ENTITY_SPEED(p);
    const float target = base * mult;
    if (hs < 0.8f || hs > target + 0.5f || hs > 12.f) return;
    const float f = std::max(0.f, std::min(1.5f, 0.6f * (target - hs) + 0.3f));
    ENTITY::APPLY_FORCE_TO_ENTITY(p, 1, game::vec(0.f, f, 0.f), game::vec(0, 0, 0), 0, TRUE, TRUE, TRUE, FALSE, TRUE);
}

// The story wallet is inventory item 7C407083 in slot F8248DC6 of your story character; the record's quantity (+0x30) is the
// cash on the HUD (2480 -> 2447 when 33 was spent, 2026-12). This read is for the display; wallet.cpp changes it (research\cash\NOTES.md).
bool walletRecord(uint64_t guid[2], uint32_t* qty) {
    constexpr uint32_t kWalletItem = 0x7C407083u, kWalletSlot = 0xF8248DC6u;
    const int inv = vh::invoke<int>(0x5C09919CEC2DCB5Dull, game::basePed());  // _INVENTORY_GET_INVENTORY_ID_FROM_PED
    if (inv == -1) return false;
    alignas(16) uint64_t zero[8] = {}, g[8] = {}, d[16] = {};
    if (!vh::invoke<BOOL>(0xE7A37576779202C1ull, inv, zero, kWalletItem, kWalletSlot, g)) return false;  // INVENTORY_GET_GUID_FROM_ITEMID
    if (!vh::invoke<BOOL>(0x3B546F7668FF1710ull, inv, g, d, FALSE)) return false;                        // INVENTORY_GET_INVENTORY_ITEM
    guid[0] = g[0];
    guid[1] = g[1];
    memcpy(qty, reinterpret_cast<const uint8_t*>(d) + 0x30, 4);
    return true;
}

namespace {
// Player > Cash: "$12,345", refreshed at most twice a second while the row is on screen.
std::string cashText() {
    static double s_next = 0;
    static std::string s_text;
    const double t = util::now();
    if (t < s_next) return s_text;
    s_next = t + 0.5;
    uint64_t g[2] = {};
    uint32_t q = 0;
    if (!walletRecord(g, &q)) return s_text = "n/a";
    std::string digits = std::to_string(q), out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return s_text = "$" + out;
}
}  // namespace

namespace {
int g_cashIdx = 3;  // $10,000
const int64_t kCashSteps[] = {1000, 2500, 5000, 10000, 15000, 20000};
std::string money(int64_t v) {
    std::string d = std::to_string(v), out;
    for (size_t i = 0; i < d.size(); ++i) {
        if (i && (d.size() - i) % 3 == 0) out += ',';
        out += d[i];
    }
    return "$" + out;
}
std::vector<std::string> cashLabels() {
    std::vector<std::string> v;
    for (int64_t a : kCashSteps) v.push_back(money(a));
    return v;
}
int g_buckIdx = 4;  // $100,000
const int64_t kBuckSteps[] = {1000, 5000, 15000, 50000, 100000, 500000, 1000000, 10000000, 100000000, 999999999};
std::vector<std::string> buckLabels() {
    std::vector<std::string> v;
    for (int64_t a : kBuckSteps) v.push_back(money(a));
    return v;
}
// Player > BuckMe: your bank balance as the game counts it (every bank account), at most once a second while on screen.
std::string buckText() {
    static double s_next = 0;
    static std::string s_text;
    const double t = util::now();
    if (t < s_next) return s_text;
    s_next = t + 1.0;
    int64_t all[4] = {};
    return s_text = wallet::balances(all) == wallet::Result::Ok ? money(all[1]) : "n/a";
}
void buckChange(bool absolute) {
    const int64_t amount = kBuckSteps[std::max(0, std::min(g_buckIdx, int(sizeof kBuckSteps / sizeof *kBuckSteps) - 1))];
    int64_t before = 0, after = 0;
    const wallet::Result r = absolute ? wallet::set(amount, &before, &after, wallet::Bucket::Bank)
                                      : wallet::add(amount, &before, &after, wallet::Bucket::Bank);
    if (r == wallet::Result::Ok) {
        util::notify("BuckMe %s -> %s. The game's bank screens show it once you open them", money(before).c_str(), money(after).c_str());
        if (after < before + amount && !absolute) util::notify("BuckMe holds at most %s here", money(wallet::kBuckMeCap).c_str());
    }
    else if (r == wallet::Result::AtLimit) util::notify("BuckMe is already at %s", money(wallet::kBuckMeCap).c_str());
    else util::notify("BuckMe not changed: %s", wallet::text(r));
}
void cashChange(bool absolute) {
    const int64_t amount = kCashSteps[std::max(0, std::min(g_cashIdx, int(sizeof kCashSteps / sizeof *kCashSteps) - 1))];
    int64_t before = 0, after = 0;
    const wallet::Result r = absolute ? wallet::set(amount, &before, &after) : wallet::add(amount, &before, &after);
    if (r == wallet::Result::Ok) {
        util::notify("Cash %s -> %s. The game shows it after your next purchase or shop visit", money(before).c_str(), money(after).c_str());
        if (after < before + amount && !absolute) util::notify("The wallet holds at most %s; bigger purchases come out of your BuckMe account", money(wallet::kWalletCap).c_str());
    }
    else util::notify("Cash not changed: %s", wallet::text(r));
}
}  // namespace

State& state() { return S; }

void applyOffs(const State& b) {
    Ped p = game::me();
    if (!p.valid()) return;
    if (b.god && !S.god) { ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE); ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, TRUE); }
    if (b.invisible && !S.invisible) ENTITY::SET_ENTITY_VISIBLE(p, TRUE);
    if (b.freeze && !S.freeze) ENTITY::FREEZE_ENTITY_POSITION(p, FALSE);
    if (b.policeIgnore && !S.policeIgnore) PLAYER::SET_POLICE_IGNORE_PLAYER(p, FALSE);
    if (b.everyoneIgnore && !S.everyoneIgnore) PLAYER::SET_EVERYONE_IGNORE_PLAYER(p, FALSE);
    if (b.noRagdoll && !S.noRagdoll) PED::SET_PED_CAN_RAGDOLL(p, TRUE);
    if (b.neverWanted != S.neverWanted) neverWantedChanged();
    if (std::fabs(b.runSpeed - 1.f) > 0.001f && std::fabs(S.runSpeed - 1.f) <= 0.001f) PED::SET_PED_MOVE_RATE_OVERRIDE(p, 1.0f);
    g_nextSlow = 0;  // apply the "on" side at once
}

void reset() {
    State before = S;
    S = State{};
    applyOffs(before);
}

int buildMenu(int nsfwMenu) {
    int id = ui::create("Player", "player");
    const int policeMenu = ui::create("Police", "player");
    const int moneyMenu = ui::create("Money", "player");
    const int movementMenu = ui::create("Movement & Camera", "player");
    int bodyFatMenu = physique::buildMenu(physique::Axis::Fat);
    int muscleMenu = physique::buildMenu(physique::Axis::Muscle);
    int profileMenu = ui::create("Criminal Profile", "player_criminal_profile");
    std::vector<std::string> ranks;
    for (const auto& entry : kProfiles) ranks.emplace_back(entry.name);
    ui::get(profileMenu)
        .info("Jason", "Current Criminal Profile in the game.", [] { return profileName(kJasonProfile); })
        .info("Lucia", "Current Criminal Profile in the game.", [] { return profileName(kLuciaProfile); })
        .info("Playing as", "Apply changes this character's profile.", [] {
            const auto ch = activeProfile();
            return std::string(ch == kJasonProfile || ch == kLuciaProfile ? profileOwner(ch) : "Unavailable");
        })
        .list("New Profile", &g_profileChoice, ranks, "Choose a rank, then select Apply. Irredeemable sets the story's permanent condition.")
        .action("Apply to Current Character", "Sets your chosen rank and verifies it. Choosing a lower severity also clears the Irredeemable condition.", applyProfile);
    // Each toggle remembers the state before the change so applyOffs() can undo exactly that.
    auto changed = [](bool State::*flag) {
        return [flag] { State b = S; b.*flag = !(S.*flag); applyOffs(b); };
    };
    ui::get(id)
        .toggle("God Mode", &S.god, "Invincible and immune to damage. Re-applied every half second, because the game's scripts reset it.",
                changed(&State::god))
        .toggle("Invisible", &S.invisible, "Hides your character.", changed(&State::invisible))
        .action("Heal & Restore Vitals", "Full health and all six vitals.", [] { heal(); util::notify("Healed"); })
        .toggle("Infinite Focus", &S.infiniteFocus, "Keeps the Focus meter full. Use your normal Focus control to activate it.")
        .link("Police", policeMenu, "Wanted stars, police reactions and your criminal profile.")
        .link("Money", moneyMenu, "Cash in your wallet and your BuckMe balance.")
        .link("Movement & Camera", movementMenu, "Movement, stamina, noclip and first-person controls.")
        .link("Body Fat", bodyFatMenu, "Change Jason's or Lucia's visible body shape.")
        .link("Muscle", muscleMenu, "Change muscle definition while keeping body fat and clothing.")
        .action("Bring Other Protagonist", "Brings your story partner. If the story keeps them hidden, summons a companion with their appearance.", bringOtherProtagonist)
        .link("NSFW", nsfwMenu, "Nudity and intimate body components.");

    ui::get(movementMenu)
        .toggle("Freeze Player", &S.freeze, "Locks your character in place.", changed(&State::freeze))
        .real("Run Speed", &S.runSpeed, 1.0f, 1.5f, 0.05f, "%.2fx", "Faster walking, running and sprinting on foot. GTA VI drives on-foot speed from animation and ignores move rates above 1.15, so the gain tops out around +15-20%.",
              [] { if (std::fabs(S.runSpeed - 1.f) <= 0.001f) PED::SET_PED_MOVE_RATE_OVERRIDE(game::me(), 1.0f); })
        .toggle("No Ragdoll", &S.noRagdoll, "You don't fall over when hit.", changed(&State::noRagdoll))
        .toggle("Unlimited Stamina", &S.stamina, "Sprint forever.");
    noclip::toggleRow(ui::get(movementMenu));
    firstperson::rows(ui::get(movementMenu));

    ui::get(policeMenu)
        .toggle("Police Ignore You", &S.policeIgnore, "Police won't react to you.", changed(&State::policeIgnore))
        .toggle("Everyone Ignores You", &S.everyoneIgnore, "No ped reacts to you.", changed(&State::everyoneIgnore))
        .toggle("Never Wanted", &S.neverWanted, "Keeps your wanted level at zero and the cap at 0 stars.", changed(&State::neverWanted))
        .action("Clear Wanted Level", "Clears your current wanted level.", [] {
            clearWanted();
        })
        .integer("Wanted Level", &S.wanted, 0, 5, 1, "%d stars", "Pick a level, then use Set Wanted Level.")
        .action("Set Wanted Level", "Clears, then raises your wanted level to the value above.", [] {
            if (S.wanted == 0) return clearWanted();
            setWanted(S.wanted);
            util::notify("Wanted level %d", PLAYER::GET_PLAYER_WANTED_LEVEL(game::me()));
        })
        .link("Criminal Profile", profileMenu, "View both protagonists' ranks and change the active character's rank.");

    ui::get(moneyMenu)
        .info("Cash", "Your story character's wallet as the game's inventory reports it, refreshed twice a second. Add Cash and Set Cash "
              "below change it. n/a while it can't be read.", cashText).exp()
        .list("Cash Amount", &g_cashIdx, cashLabels(), "The amount Add Cash adds, or Set Cash sets your wallet to. GTA VI caps pocket cash at $20,000 per character: above that, shops reject your purchases.").exp();
    {
        std::string why;
        const bool ok = wallet::supported(&why);
        const char* tail = " The Cash row above shows the new amount at once, but the game's own cash display only catches up after your next "
                           "purchase or when you open a shop. The wallet holds at most $20,000 (the game's own limit; shops take cash for purchases up to $1,000 "
                           "and charge bigger ones to your BuckMe account). Needs at least $1 in your wallet first (the game removes an empty cash item). "
                           "Works through the game's inventory code on game build 1.0.2.1 only.";
        ui::get(moneyMenu)
            .action("Add Cash", ok ? std::string("Adds the Cash Amount to your wallet.") + tail : "Not available: " + why + ".", [] { cashChange(false); });
        if (ok) ui::get(moneyMenu).exp(); else ui::get(moneyMenu).na();
        ui::get(moneyMenu)
            .action("Set Cash", ok ? std::string("Sets your wallet to exactly the Cash Amount.") + tail : "Not available: " + why + ".", [] { cashChange(true); });
        if (ok) ui::get(moneyMenu).exp(); else ui::get(moneyMenu).na();
        const char* buckTail = " Your bank balance is BuckMe plus any savings account; Add raises BuckMe. The row above shows the new balance at once; the "
                               "game's bank screens catch up when you open them. At most $999,999,999. Works through the game's inventory code on game build 1.0.2.1 only.";
        ui::get(moneyMenu)
            .info("BuckMe", "Your bank balance as the game counts it (BuckMe plus any savings account), refreshed once a second. n/a while it can't be read.", buckText).exp()
            .list("BuckMe Amount", &g_buckIdx, buckLabels(), "The amount Add BuckMe adds to your BuckMe balance.").exp()
            .action("Add BuckMe", ok ? std::string("Adds the BuckMe Amount to your BuckMe balance.") + buckTail : "Not available: " + why + ".", [] { buckChange(false); });
        if (ok) ui::get(moneyMenu).exp(); else ui::get(moneyMenu).na();
        ui::get(moneyMenu)
            .action("Set BuckMe", "Not available yet: setting the BuckMe balance doesn't work reliably, so it's switched off. Use Add BuckMe.", [] {})
            .na();
    }
    return id;
}

void tick(double now) {
    Ped p = game::me();
    if (!p.valid()) return;
    if (S.infiniteFocus && PLAYER::IS_SPECIAL_ABILITY_ENABLED(p, 0))
        vh::invoke<void>(0x74C5D2DAF356C98Eull, p, 0, 1.f);
    S.runSpeed = std::max(1.0f, std::min(1.5f, S.runSpeed));  // older settings allowed up to 3.0
    if (std::fabs(S.runSpeed - 1.f) > 0.001f) runBoost(p, S.runSpeed);
    if (S.neverWanted) {
        PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
        PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, TRUE);
    }
    if (now < g_nextSlow) return;
    g_nextSlow = now + 0.5;
    maintainCompanion();
    if (S.god) { ENTITY::SET_ENTITY_INVINCIBLE(p, TRUE); ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, FALSE); }
    if (S.invisible) ENTITY::SET_ENTITY_VISIBLE(p, FALSE);
    if (S.freeze) ENTITY::FREEZE_ENTITY_POSITION(p, TRUE);
    if (S.policeIgnore) PLAYER::SET_POLICE_IGNORE_PLAYER(p, TRUE);
    if (S.everyoneIgnore) PLAYER::SET_EVERYONE_IGNORE_PLAYER(p, TRUE);
    if (S.neverWanted) PLAYER::SET_MAX_WANTED_LEVEL(0);
    if (S.noRagdoll) PED::SET_PED_CAN_RAGDOLL(p, FALSE);
    if (S.stamina) PED::_RESTORE_PED_STAMINA(p, 100.f);
}

}  // namespace player
