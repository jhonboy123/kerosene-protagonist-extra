// Kerosene - Bodyguards: armed peds that follow you, ride with you and fight for you.
//
// Built on the engine (engine.h), not on the hook: no natives, no hook types, no build numbers here.
//
// Each guard takes the player's relationship group and joins the player's ped group when the game has one.
// Guards ignore the game's fear events and run only what the watchdog (tick) gives them:
//  * fight: anyone shooting, fighting or hurting you, or fighting a guard, is a foe until dead or calm.
//    The squad splits across them and shoots from where they stand. A bigger wave does not make them run:
//    the combat settings that make the game's combat task flee are switched off (kStandAndFight; the build
//    table in src/builds/ says what each one is called in the running game);
//  * regroup: if you move off during a fight, a guard left behind runs back to its slot, then fights again;
//  * follow: a follow task to their formation slot, used when nobody is shooting;
//  * ride: guards left outside your vehicle are seated in free passenger seats, and leave when you do;
//  * keep up: a guard left behind after a teleport, once the fight is over, is moved back.
// Guard references are kept in state.ini so a hot reload keeps control of them.
#include "core.h"
#include "engine.h"

namespace bodyguards {
namespace {
using engine::Handle;
using engine::Vec3;
namespace ent = engine::entity;
namespace pd = engine::ped;
namespace wd = engine::world;
namespace cb = engine::combat;

constexpr int kMax = 7;  // one per formation slot; the game's group took 12 in a test, so this is our limit
constexpr float kCatchUp = 30.f, kThreatRadius = 70.f;

// Stand and shoot: no flee decision, no cover, no charge, no chase, no backing off, no flinching.
// The security models use the game's GUARD combat profiles, which can be overwhelmed and have a 30%
// last-man flee: that was the "more cops arrive and they run" decision.
const cb::Style& standAndFight() {
    static const cb::Style s = [] {
        using F = cb::Flag;
        using V = cb::Float;
        cb::Style st;
        st.ability = cb::Ability::Professional;
        st.movement = cb::Movement::Stationary;  // shoot from where they stand
        st.range = cb::Range::VeryFar;           // people spraying from down the street still get shot
        st.targetLoss = cb::TargetLoss::NeverLoseTarget;
        st.on = {F::AlwaysFight, F::DisableFleeFromCombat, F::DisableBulletReactions, F::DisableEntryReactions,
                 F::DisablePinnedDown, F::DisableReactToBuddyShot, F::DisableSeekDueToLineOfSight,
                 F::CanFightArmedPedsWhenNotArmed, F::UseVehicle, F::LeaveVehicles, F::DoDrivebys, F::CanShootFromBoat};
        st.off = {F::AlwaysFlee, F::CanBeOverwhelmed, F::CanCharge, F::CanChaseTargetOnFoot, F::CanCommandeerVehicles,
                  F::CanInvestigate, F::FleeIfVehicleDamaged, F::FleeWhilstInVehicle, F::MaintainMinDistanceToTarget,
                  F::OpenCombatWhenDefensiveAreaIsReached, F::PermitChargeBeyondDefensiveArea,
                  F::QuitWhenTargetFleesInteractionFight, F::SwitchToAdvanceIfCantFindCover, F::UseCover,
                  F::FleeIfAnyPassengerDamagedByTarget, F::WaitToFleeUntilSiege, F::WaitToFleeUntilBreach,
                  F::AllowFleeAsAmbientBoatOwner, F::FleeIfAmbientAndInDifferentInteriorThanTarget,
                  F::IntimidatedWhenDisarmed};
        st.floats = {{V::ChanceOfLastManFleeFromCombat, 0.f}, {V::BulletReactionChance, 0.f},
                     {V::StumbleOnShotAtChance, 0.f}, {V::DisarmWhenShotChance, 0.f},
                     {V::MinimumDistanceToTarget, 0.f}, {V::PinnedDownHeavilySuppressedAmount, -1.f},
                     {V::PinnedDownModeratelySuppressedAmount, -1.f}, {V::StartStandAndFireDistance, 250.f},
                     {V::MaxShootingDistance, 100.f}, {V::TriggerChargeTimeFar, 100000.f},
                     {V::TriggerChargeTimeNear, 100000.f}};
        return st;
    }();
    return s;
}

struct Preset { const char* label; const char* models[3]; };
const Preset kPresets[] = {
    {"Private Security", {"s_m_x_aa_privatesecurityhighend_00", "s_m_x_aa_privatesecurityhigh_00", nullptr}},
    {"SWAT (Armored)", {"s_m_x_aa_armoredswat_00", nullptr, nullptr}},
    {"SWAT (Light)", {"s_m_x_aa_lightarmoredswat_00", nullptr, nullptr}},
    {"Elite Coast Guard", {"s_m_x_aa_elitecoastguardheavy_00", "s_m_x_aa_elitecoastguardlight_00", "s_m_x_aa_elitecoastguard_00"}},
    {"Penthouse Security", {"g_m_m_penthouse_security_00", "g_m_m_penthouse_security_01", nullptr}},
    {"Bouncers", {"s_m_m_aa_bouncerhigh_00", "s_m_x_aa_bouncerlow_00", nullptr}},
    {"Guardia", {"g_m_m_guardia_grd_00", "g_m_m_guardia_00", "g_f_m_guardia_00"}},
    {"Hitman", {"cs_the_hitman", "cs_hitman", nullptr}},
    {"Valentina's Bodyguard", {"cs_valentinabodyguard", nullptr, nullptr}},
    {"Female Security", {"s_f_x_aa_privatesecurityhighend_00", "s_f_x_di_privatesecurity_00", "s_f_x_aa_securityguard_00"}},
};
const char* const kHealthNames[] = {"Normal", "Tough (2x)", "Tank (4x)", "Invincible"};
// Formation slots around the leader: x right, y forward (metres).
const float kSlots[kMax][2] = {{-1.4f, -1.2f}, {1.4f, -1.2f}, {-2.4f, -2.6f}, {2.4f, -2.6f}, {0.f, -3.0f}, {-3.4f, -0.2f}, {3.4f, -0.2f}};
Vec3 slotOffset(int slot) { return Vec3{kSlots[slot % kMax][0], kSlots[slot % kMax][1], 0.f}; }

struct Guard {
    Handle ped;
    std::string name;
    Handle target;              // who it was told to fight
    double deadAt = 0, seatSince = 0, exitSince = 0;
    double taskedAt = 0;        // when we last gave it a follow or combat task
    double stuckSince = 0;      // following, far from you and not moving
    double leashAt = 0;         // last time we put them back in their slot
    float lastDist = 0;         // distance to you last tick, to catch a guard bolting away
    Handle ride;                // the vehicle it rides in with you
    int followPace = 0;         // the pace of its follow task (1 walk, 2 run, 3 sprint), 0: none
    bool regrouping = false;    // in a fight, running back to its slot because you moved off
};
std::vector<Guard> g_guards;

// Everyone the squad is fighting. A ped becomes a foe by fighting or hurting you or a guard, or by being
// shot at by you; it stays one until dead, gone, out of range, or calm for kForget seconds.
struct Foe {
    Handle ped;
    double seen = 0;
    bool ordered = false;  // Attack Aimed Target: everyone's priority until it's dead
};
std::vector<Foe> g_foes;
constexpr double kForget = 8.0;
int g_preset = 0, g_weapon = 1, g_health = 1, g_count = 2;  // weapon: a weapon-set index, or the last entry for none
bool g_defend = true, g_assist = true, g_rideAlong = true, g_keepUp = true, g_hold = false;
Handle g_leader;
double g_nextThink = 0, g_nextRegroup = 0, g_nextRegister = 0;
bool g_loaded = false, g_dirty = false;  // dirty: the guard list changed, refresh the open menu (UI fiber)
int g_pending = 0;  // hires queued on the worker fiber, not created yet

std::string ref(const Handle& e) { return util::fmt("%016llX:%016llX", (unsigned long long)e.a, (unsigned long long)e.b); }

void save() {
    g_dirty = true;
    std::string v;
    for (const Guard& g : g_guards) v += (v.empty() ? "" : ",") + ref(g.ped);
    util::Ini ini;
    ini.load(util::dataDir() + L"state.ini");
    ini.set("bodyguards", v);
    ini.save(util::dataDir() + L"state.ini", "# Kerosene runtime state (used to recover after a hot reload)\n");
}

bool isGuard(const Handle& e) {
    for (const Guard& g : g_guards) if (g.ped == e) return true;
    return false;
}

int alive() {
    int n = 0;
    for (const Guard& g : g_guards) n += g.deadAt == 0 ? 1 : 0;
    return n;
}

Vec3 slotPos(const Handle& around, int slot) {
    const Vec3 o = slotOffset(slot);
    Vec3 p = ent::offset(around, o.x, o.y, 0.f);
    float z;
    if (wd::groundZ(p, &z) && std::fabs(z - p.z) < 2.5f) p.z = z;  // not a roof above you
    return p;
}

int maxHealth() { return g_health == 2 ? 800 : g_health == 1 ? 400 : 200; }

// No fear. They ignore the game's fear and shock events and run only our tasks: follow, or fight;
// the watchdog spots threats for them.
void harden(const Handle& p) {
    pd::ignoreEvents(p);
    pd::setAim(p, 100, 400);
    cb::apply(p, standAndFight());
    pd::resistKnockdown(p);
}

// Bullets must not knock an invincible guard around. Re-applied every tick: a burst of fire clears it.
void brace(const Handle& p) {
    pd::ignoreEvents(p);
    const bool god = g_health == 3;
    ent::setInvincible(p, god);
    pd::setRagdoll(p, !god);
}

// Everything that makes a ped one of yours. No waits: callable from either fiber.
void enlist(const Handle& p, bool arm) {
    ent::keep(p);
    const Handle m = wd::player();
    pd::setSide(p, pd::side(m));
    // The player's ped group. The game takes it away during a wanted chase (and won't make the player the
    // leader of a new one); guards then follow on our own task until it's back.
    const Handle group = pd::groupOf(m);
    if (!g_hold && group.valid()) {
        pd::joinGroup(p, group);
        // The game's own "catch up to the leader" teleport is the pop that looks like a respawn.
        pd::setGroupTeleport(p, group, false);
    }
    harden(p);
    ent::setHealth(p, maxHealth());
    brace(p);
    // A ped created into gunfire is already fleeing by the time we get the handle. Drop that task
    // before the watchdog gives them a real one, or the first thing they do is run.
    pd::clearTasks(p, true);
    if (arm && g_weapon < pd::weaponSetCount()) pd::giveWeaponSet(p, g_weapon);
}

void applyHealth() {
    for (Guard& g : g_guards) {
        if (g.deadAt != 0 || !ent::exists(g.ped)) continue;
        ent::setHealth(g.ped, maxHealth());
        brace(g.ped);
    }
}

// The model to use for the n-th guard of a preset: its variants in turn, skipping ones the game rejects.
uint64_t presetModel(int preset, int n, std::string* name) {
    const Preset& pr = kPresets[preset];
    int count = 0;
    while (count < 3 && pr.models[count]) ++count;
    for (int k = 0; k < count; ++k) {
        const char* nm = pr.models[(n + k) % count];
        const uint64_t key = util::modelKey(nm);
        const models::Model* m = models::find(models::PEDS, key);
        if (m && m->state < 0) continue;
        *name = models::prettyName(nm);
        return key;
    }
    return 0;
}

int freeSeat(const Handle& v) {
    for (int s = 0; s < 8; ++s)
        if (engine::vehicle::seatFree(v, s)) return s;
    return -2;
}

bool seat(Guard& g, const Handle& v) {
    const int s = freeSeat(v);
    if (s < 0 || !pd::putInVehicle(g.ped, v, s)) return false;
    g.ride = v;
    return true;
}

void fight(Guard& g, const Handle& t, double now, bool clear) {
    // Clearing every tick, which a stuck flee flag used to do under heavy fire, snaps the ped to idle
    // and back: they stand in place and twitch. Clear only on a direct order.
    if (clear) pd::clearTasks(g.ped, true);
    g.target = t;
    g.followPace = 0;
    g.taskedAt = now;
    g.regrouping = false;
    pd::fight(g.ped, t);
    cb::apply(g.ped, standAndFight());  // the task loads the profile's own settings; put "stand here, never flee" back
}

// refresh: this ped is hostile right now, so the forget-timer starts over. A ped only "in combat" because
// our guards are shooting them is recorded once and then ages out, so a downed body doesn't pin the squad.
void markFoe(const Handle& p, double now, bool ordered = false, bool refresh = true) {
    for (Foe& f : g_foes)
        if (f.ped == p) {
            if (refresh) f.seen = now;
            f.ordered = f.ordered || ordered;
            return;
        }
    g_foes.push_back({p, now, ordered});
}

// Group membership is kept for the game's own help (seat entry); following itself is our task, so it holds
// whether or not the game lets them in the group.
void regroup() {
    const Handle m = wd::player();
    const uint32_t side = pd::side(m);
    if (g_guards.empty()) return;
    const Handle group = pd::groupOf(m);
    for (Guard& g : g_guards) {
        if (g.deadAt != 0 || !ent::exists(g.ped)) continue;
        // Resetting combat style in the middle of a firefight restarts the shooting animation.
        if (g_foes.empty()) harden(g.ped);
        pd::setSide(g.ped, side);
        // In a fight the group follow task cancels combat, so they only rejoin the group once it's over.
        if (g_hold || !group.valid() || !g_foes.empty()) continue;
        if (!pd::inGroup(g.ped, group)) pd::joinGroup(g.ped, group);
        pd::setGroupTeleport(g.ped, group, false);
    }
}

void loadSaved() {
    g_loaded = true;
    util::Ini ini;
    ini.load(util::dataDir() + L"state.ini");
    for (const std::string& s : util::split(ini.get("bodyguards"), ',')) {
        if (s.size() != 33 || s[16] != ':') continue;
        Handle p;
        p.a = strtoull(s.substr(0, 16).c_str(), nullptr, 16);
        p.b = strtoull(s.substr(17).c_str(), nullptr, 16);
        if (!ent::exists(p) || ent::isDead(p) || p == wd::player() || isGuard(p)) continue;
        Guard g;
        g.ped = p;
        g.name = models::prettyName(peds::nameOf(ent::model(p)));
        harden(p);
        g_guards.push_back(g);
    }
    if (!g_guards.empty()) {
        util::log("bodyguards: %zu taken back after a reload", g_guards.size());
        regroup();
    }
    save();
}

// Update the foe list: anyone in combat with you or a guard, anyone who hurt you or a guard, and the ped
// you're shooting at. Damage is only looked up when the game says you or a guard took some.
void scanFoes(double now) {
    const Handle m = wd::player();
    if (g_assist && wd::playerShooting()) {
        const Handle t = wd::aimedEntity();
        if (ent::isPed(t) && t != m && !isGuard(t) && !pd::isDown(t)) markFoe(t, now);
    }
    if (g_defend) {
        std::vector<Handle> side{m}, hurt;
        for (const Guard& g : g_guards)
            if (g.deadAt == 0) side.push_back(g.ped);
        for (const Handle& e : side)
            if (ent::damagedByAnyPed(e)) hurt.push_back(e);
        for (const Handle& p : wd::nearbyPeds(kThreatRadius, 64)) {
            if (p == m || isGuard(p) || pd::isDown(p)) continue;
            // Hostile: shooting, fighting you, or the one who just hurt you or a guard. That refreshes
            // the timer. Fighting a guard only counts once, so guards shooting a corpse don't keep it.
            bool hostile = pd::isShooting(p) || pd::inCombatWith(p, m);
            for (size_t i = 0; i < hurt.size() && !hostile; ++i) hostile = ent::damagedBy(hurt[i], p);
            if (hostile) {
                markFoe(p, now);
                continue;
            }
            for (size_t i = 1; i < side.size(); ++i)
                if (pd::inCombatWith(p, side[i])) { markFoe(p, now, false, false); break; }
        }
        for (const Handle& e : hurt) ent::clearDamage(e);  // the flags stay set otherwise
    }
    const Vec3 here = ent::position(m);
    g_foes.erase(std::remove_if(g_foes.begin(), g_foes.end(), [&](const Foe& f) {
        if (!ent::exists(f.ped) || pd::isDown(f.ped)) return true;
        if (f.ordered) return false;
        return now - f.seen > kForget || engine::dist(ent::position(f.ped), here) > kThreatRadius * 1.5f;
    }), g_foes.end());
}

// Pace to follow at: yours, one step up when they've fallen behind.
int followPace(const Handle& m, float behind) {
    const float v = ent::speed(m);
    int pace = v < 2.2f ? 1 : v < 5.f ? 2 : 3;
    if (behind > 7.f) pace = std::min(3, pace + 1);
    return pace;
}

void think(double now) {
    const Handle m = wd::player();
    if (!ent::exists(m)) return;
    // A model change, a story switch, or the game dropping the group during a chase:
    // put the guards back with the current player ped.
    if (m != g_leader || now >= g_nextRegroup) {
        g_leader = m;
        g_nextRegroup = now + 2.0;
        regroup();
    }
    bool changed = false;
    for (size_t i = 0; i < g_guards.size();) {
        Guard& g = g_guards[i];
        if (!ent::exists(g.ped)) {
            g_guards.erase(g_guards.begin() + long(i));
            changed = true;
            continue;
        }
        if (g.deadAt == 0 && ent::isDead(g.ped)) {
            g.deadAt = now;
            g_dirty = true;
            util::notify("Bodyguard down (%d left)", alive());
        }
        if (g.deadAt != 0 && now - g.deadAt > 10.0) {  // leave the body a moment, then clean up
            Handle p = g.ped;
            ent::remove(p);
            g_guards.erase(g_guards.begin() + long(i));
            changed = true;
            continue;
        }
        ++i;
    }
    if (changed) save();
    if (g_guards.empty()) return;

    const Handle veh = wd::playerVehicle();
    const Vec3 here = ent::position(m);
    const bool grounded = !ent::inAir(m) && !pd::isFalling(m);  // no catching up mid-air
    scanFoes(now);
    const bool tell = now >= g_nextRegister;
    // Ordered targets first, then whoever is closest to you. Stable enough that the squad does not
    // reshuffle every shot. Each guard keeps one until that ped is down, then takes the next free one.
    struct Cand { Handle ped; bool ordered; float d; };
    std::vector<Cand> cands;
    for (const Foe& f : g_foes) {
        if (!ent::exists(f.ped) || pd::isDown(f.ped)) continue;
        cands.push_back({f.ped, f.ordered, engine::dist(ent::position(f.ped), here)});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
        if (a.ordered != b.ordered) return a.ordered;
        return a.d < b.d;
    });
    std::vector<Handle> taken;
    int slot = 0;
    for (Guard& g : g_guards) {
        if (g.deadAt != 0) continue;
        const int mySlot = slot++;
        const Handle gv = pd::vehicleUsing(g.ped);
        const Vec3 at = ent::position(g.ped);
        brace(g.ped);

        // Ride with you: give the group AI a moment to walk in, then seat them.
        if (g_rideAlong && !g_hold && veh.valid()) {
            if (gv == veh) { g.seatSince = 0; g.ride = veh; }
            else if (!gv.valid()) {
                if (g.seatSince == 0) g.seatSince = now;
                if (now - g.seatSince > 2.5 && engine::dist(at, here) < 60.f && seat(g, veh)) g.seatSince = 0;
            }
        } else {
            g.seatSince = 0;
        }
        // Get out when you do.
        if (!veh.valid() && gv.valid() && gv == g.ride) {
            if (g.exitSince == 0) {
                g.exitSince = now;
                pd::leaveVehicle(g.ped);
            } else if (now - g.exitSince > 4.0 && grounded) {
                ent::teleport(g.ped, slotPos(m, mySlot));
                g.exitSince = 0;
                g.ride = Handle{};
            }
        } else if (!gv.valid()) {
            g.exitSince = 0;
            if (!veh.valid()) g.ride = Handle{};
        }

        // Tell them about new arrivals, but not every foe every tick: re-registering restarts their aim.
        if (tell)
            for (const Foe& f : g_foes) pd::registerTarget(g.ped, f.ped);

        // Fight. One combat task, kept until that target is down. Not while riding in your moving vehicle:
        // a combat task gets them out.
        const bool riding = veh.valid() && gv == veh && ent::speed(veh) > 3.f;
        const auto isFoe = [&](const Handle& p) {
            for (const Cand& c : cands) if (c.ped == p) return true;
            return false;
        };
        if (g.target.valid() && !isFoe(g.target)) g.target = Handle{};
        if (!g_foes.empty()) {
            const Handle group = pd::groupOf(m);
            if (group.valid() && pd::inGroup(g.ped, group)) pd::leaveGroup(g.ped);
            // A defensive sphere makes them path around you. That path is the "running away".
            pd::clearDefensiveArea(g.ped);
        }
        // You moved off during a fight (they stand still while fighting). Run back to the slot, then fight
        // again from there. Not a teleport: that is what looked like respawning.
        const Vec3 off = slotOffset(mySlot);
        const float fromSlot = engine::dist2d(at, ent::offset(m, off.x, off.y, 0.f));
        const bool youMoving = ent::speed(m) > 1.5f;
        const bool onFootFight = !g_foes.empty() && !g_hold && !veh.valid() && !gv.valid();
        if (onFootFight && !g.regrouping && fromSlot > 7.f && now - g.taskedAt > 1.5) {
            pd::follow(g.ped, m, off, 3.f);
            g.regrouping = true;
            g.taskedAt = now;
        } else if (g.regrouping && (!onFootFight || (fromSlot < 3.f && !youMoving) || fromSlot < 1.5f)) {
            g.regrouping = false;
            g.target = Handle{};  // hand out a combat task below
            g.taskedAt = 0;
        }
        if (!riding && !cands.empty() && !g.regrouping) {
            const auto takenAlready = [&](const Handle& p) {
                for (const Handle& u : taken) if (u == p) return true;
                return false;
            };
            Handle best;
            if (g.target.valid() && !takenAlready(g.target)) best = g.target;
            if (!best.valid()) {
                for (const Cand& c : cands)
                    if (!takenAlready(c.ped)) { best = c.ped; break; }
            }
            if (best.valid()) taken.push_back(best);
            // "In combat" reads 0 for guards that are shooting in this build, so this check is slow on purpose:
            // a fresh combat task restarts the aim.
            const bool cooled = now - g.taskedAt >= 6.0;
            const bool lost = !g.target.valid() || g.target != best;
            // Only nudge a guard who has gone quiet. Never clear: clearing under fire is the twitch.
            const bool quiet = cooled && best.valid() && best == g.target && !pd::isShooting(g.ped) &&
                               !pd::inCombatWith(g.ped, best);
            if (best.valid() && (lost || quiet)) fight(g, best, now, false);
        }

        if (g_foes.empty()) g.regrouping = false;
        // Keep Up: only once the fight is over (you teleported, or a guard got stuck far behind).
        if (g_keepUp && !g_hold && grounded && !gv.valid() && g_foes.empty()) {
            const float d = engine::dist(at, here);
            if (d > kCatchUp && now - g.leashAt > 4.0) {
                ent::teleport(g.ped, slotPos(m, mySlot));
                ent::setHeading(g.ped, ent::heading(m));
                g.leashAt = now;
                g.followPace = 0;
            }
        }

        // Follow when there is nobody to shoot. A guard keeping up with a sprint falls back, and
        // that must not reset the task every tick.
        if (gv.valid() || g.target.valid() || g.regrouping) g.followPace = 0;
        if (!g_hold && !g.target.valid() && !g.regrouping && !veh.valid() && !gv.valid()) {
            const float d = engine::dist(at, here);
            const float gs = ent::speed(g.ped);
            const bool bolting = g.followPace == 0 && g.lastDist > 1.f && d > g.lastDist + 1.2f && gs > 3.f;
            const int pace = followPace(m, d);
            const bool stalled = d > 6.f && gs < 0.3f;
            if (!stalled) g.stuckSince = 0;
            else if (g.stuckSince == 0) g.stuckSince = now;
            const bool cooled = now - g.taskedAt > 1.0;
            const bool drifted = cooled && d > 4.5f && gs < 0.4f;
            const bool refresh = g.followPace == 0 || drifted || (bolting && cooled) ||
                                 (pace != g.followPace && cooled) || (g.stuckSince != 0 && now - g.stuckSince > 1.5);
            if (refresh) {
                if (bolting) pd::clearTasks(g.ped, true);
                pd::follow(g.ped, m, off, float(pace));
                g.followPace = pace;
                g.taskedAt = now;
                g.stuckSince = 0;
            }
        }
        g.lastDist = engine::dist(at, here);
    }
    if (tell) g_nextRegister = now + 2.0;
}

void spawn(int n) {
    const int room = kMax - int(g_guards.size()) - g_pending;
    if (room <= 0) return util::notify(g_pending ? "Still hiring: wait a moment" : "You already have %d bodyguards (the most)", kMax);
    n = std::min(n, room);
    g_pending += n;
    const int preset = g_preset;
    jobs::post(n == 1 ? "Spawning a bodyguard" : "Spawning bodyguards", [n, preset] {
        int made = 0;
        for (int i = 0; i < n; ++i) {
            --g_pending;
            if (int(g_guards.size()) >= kMax) continue;
            std::string name;
            const uint64_t key = presetModel(preset, int(g_guards.size()), &name);
            if (!key) {
                g_pending -= n - i - 1;
                return util::notify("This game build rejects the %s models", kPresets[preset].label);
            }
            engine::assets::loadModel(key, 6000);
            const Handle m = wd::player();
            const Handle veh = wd::playerVehicle();
            const int slot = int(g_guards.size());
            const Vec3 pos = veh.valid() ? ent::offset(veh, (slot % 2 ? 3.f : -3.f), -1.f - float(slot), 0.f) : slotPos(m, slot);
            Handle p;
            const bool ok = engine::assets::createPed(key, pos, ent::heading(m), &p);
            engine::assets::releaseModel(key);
            if (!ok || !ent::exists(p)) {
                util::log("bodyguards: couldn't create %s", name.c_str());
                continue;
            }
            Guard g;
            g.ped = p;
            g.name = name;
            enlist(p, true);
            if (veh.valid() && g_rideAlong) seat(g, veh);
            g_guards.push_back(g);
            ++made;
        }
        save();
        if (made == 0) return util::notify("Couldn't spawn bodyguards (ViceHook.log)");
        util::notify(made == 1 ? "Bodyguard ready (%d with you)" : "%d bodyguards ready", made == 1 ? alive() : made);
    });
}
}  // namespace

bool isBodyguard(const engine::Handle& e) { return isGuard(e); }

void dismissAll() {
    for (Guard& g : g_guards) {
        Handle p = g.ped;
        if (ent::exists(p)) ent::remove(p);
    }
    g_guards.clear();
    g_foes.clear();
    save();
}

void spawnSquad(int n) { spawn(n); }

void logState() {
    const Handle m = wd::player();
    const Handle group = pd::groupOf(m);
    util::log("bg: me %s rel %08X group %s wanted %d foes %zu build %u%s", ref(m).c_str(), pd::side(m), ref(group).c_str(),
              wd::wantedLevel(), g_foes.size(), engine::build::id(), engine::build::known() ? "" : " (no table: using the newest)");
    for (const Foe& f : g_foes) {
        util::log("bg:   foe %s dist %.1f hp %d shoot %d ragdoll %d ordered %d seen %.1f s ago", ref(f.ped).c_str(),
                  engine::dist(ent::position(f.ped), ent::position(m)), ent::health(f.ped), pd::isShooting(f.ped) ? 1 : 0,
                  pd::isRagdoll(f.ped) ? 1 : 0, f.ordered ? 1 : 0, util::now() - f.seen);
    }
    for (const Guard& g : g_guards) {
        if (!ent::exists(g.ped)) continue;
        // The combat settings as the game holds them now: 1 1 0 0 0 and last-man 0 mean the stand-and-shoot style stuck.
        util::log("bg:   %s alwaysFight %d noFlee %d overwhelmed %d alwaysFlee %d cover %d lastMan %.2f move %d regroup %d",
                  ref(g.ped).c_str(), cb::flag(g.ped, cb::Flag::AlwaysFight), cb::flag(g.ped, cb::Flag::DisableFleeFromCombat),
                  cb::flag(g.ped, cb::Flag::CanBeOverwhelmed), cb::flag(g.ped, cb::Flag::AlwaysFlee), cb::flag(g.ped, cb::Flag::UseCover),
                  cb::value(g.ped, cb::Float::ChanceOfLastManFleeFromCombat), cb::movement(g.ped), g.regrouping ? 1 : 0);
        util::log("bg: %s %s pace %d flee %d dead %d member %d rel %08X relToMe %d dist %.1f hp %d veh %d combat %d target %s", g.name.c_str(),
                  ref(g.ped).c_str(), g.followPace, pd::isFleeing(g.ped) ? 1 : 0, ent::isDead(g.ped) ? 1 : 0,
                  pd::inGroup(g.ped, group) ? 1 : 0, pd::side(g.ped), pd::relationTo(g.ped, m),
                  engine::dist(ent::position(g.ped), ent::position(m)), ent::health(g.ped), pd::vehicleUsing(g.ped).valid() ? 1 : 0,
                  g.target.valid() && pd::inCombatWith(g.ped, g.target) ? 1 : 0, g.target.valid() ? ref(g.target).c_str() : "-");
    }
}

int buildMenu() {
    const int id = ui::create("Bodyguards", "bodyguards");
    const char* const* setNames = pd::weaponSetNames();
    std::vector<std::string> presets, weaponsL(setNames, setNames + pd::weaponSetCount()), health(kHealthNames, kHealthNames + 4);
    for (const Preset& p : kPresets) presets.push_back(p.label);
    weaponsL.push_back("Unarmed");

    ui::get(id).rebuild = [presets, weaponsL, health](ui::Menu& m) {
        m.list("Guard Type", &g_preset, presets, "Who you hire. Mixed outfits where the game has more than one.")
            .list("Weapons", &g_weapon, weaponsL, "The game's weapon loadout each new guard carries.")
            .list("Toughness", &g_health, health, "Health of every guard, applied to the ones you have too.", [] { applyHealth(); })
            .integer("Squad Size", &g_count, 1, kMax, 1, "%d", "How many Spawn Squad hires.")
            .action("Spawn Squad", "Hire the squad above. They spawn in formation around you, or in your vehicle's free seats.",
                    [] { spawn(g_count); })
            .val([] { return util::fmt("%d / %d", alive(), kMax); })
            .action("Spawn One Bodyguard", "Hire a single guard.", [] { spawn(1); })
            .action("Recruit Aimed Ped", "Aim at any ped, open the menu and press this (within 20 s): it joins you as a bodyguard.", [] {
                if (int(g_guards.size()) + g_pending >= kMax) return util::notify("You already have %d bodyguards", kMax);
                const Handle t = wd::recentAimedPed(20.0);
                if (!ent::isPed(t) || pd::isPlayer(t)) return util::notify("Aim at a ped first, then press this");
                if (isGuard(t)) return util::notify("That's already one of your bodyguards");
                Guard g;
                g.ped = t;
                g.name = models::prettyName(peds::nameOf(ent::model(t)));
                pd::clearTasks(t, false);
                enlist(t, true);
                g_guards.push_back(g);
                save();
                util::notify("%s works for you now", g.name.c_str());
            })
            // ---- orders ----
            .action("Attack Aimed Target", "Aim at a ped, open the menu and press this (within 20 s): every guard goes for it until it's dead.", [] {
                const Handle t = wd::recentAimedPed(20.0);
                if (!ent::isPed(t) || isGuard(t)) return util::notify("Aim at a ped first, then press this");
                const double now = util::now();
                markFoe(t, now, true);
                int n = 0;
                for (Guard& g : g_guards) if (g.deadAt == 0 && ent::exists(g.ped)) { fight(g, t, now, true); ++n; }
                util::notify(n ? "Guards attacking" : "You have no bodyguards");
            })
            .action("Follow Me", "Call off every fight and fall in behind you. They still defend you if attacked again.", [] {
                g_hold = false;
                g_foes.clear();
                for (Guard& g : g_guards) {
                    if (g.deadAt != 0 || !ent::exists(g.ped)) continue;
                    g.target = Handle{};
                    g.followPace = 0;
                    g.regrouping = false;
                    pd::clearTasks(g.ped, false);
                }
                regroup();
                ui::refresh();
            })
            .action("Hold Position", "They stay where they are and guard the spot until you say Follow Me.", [] {
                g_hold = true;
                for (Guard& g : g_guards) {
                    if (g.deadAt != 0 || !ent::exists(g.ped)) continue;
                    pd::leaveGroup(g.ped);
                    g.followPace = 0;
                    pd::standStill(g.ped);
                }
                ui::refresh();
            }).exp()
            .action("Bring Guards to Me", "Move every guard into formation around you.", [] {
                const Handle me = wd::player();
                int slot = 0;
                for (Guard& g : g_guards) {
                    if (g.deadAt != 0 || !ent::exists(g.ped)) continue;
                    if (pd::vehicleUsing(g.ped).valid()) { ++slot; continue; }
                    ent::teleport(g.ped, slotPos(me, slot++));
                    ent::setHeading(g.ped, ent::heading(me));
                }
            })
            .action("Dismiss All", "Send every bodyguard away (they're removed).", [] {
                const size_t n = g_guards.size();
                dismissAll();
                util::notify(n ? "Bodyguards dismissed" : "You have no bodyguards");
            })
            // ---- behaviour ----
            .toggle("Defend You", &g_defend, "The whole squad splits up and shoots anyone shooting you or a guard, from beside you. They don't run off.")
            .toggle("Back Up Your Shots", &g_assist, "Whoever you shoot at joins that same fight.")
            .toggle("Ride With You", &g_rideAlong, "Get in your vehicle's free seats, and out when you get out.")
            .toggle("Keep Up", &g_keepUp, "A guard left behind after you teleport is put back beside you once the shooting stops.")
            .info("Orders", "Hold Position or Follow Me.", [] { return std::string(g_hold ? "Holding position" : "Following you"); });
        int n = 0;
        for (const Guard& g : g_guards) {
            if (!ent::exists(g.ped)) continue;
            const Handle p = g.ped;
            const bool dead = g.deadAt != 0;
            m.info(util::fmt("%d. %s", ++n, g.name.c_str()), "One of your bodyguards: health and distance.", [p, dead] {
                if (dead || !ent::exists(p) || ent::isDead(p)) return std::string("Down");
                return util::fmt("HP %d  %.0f m", ent::health(p), engine::dist(ent::position(p), ent::position(wd::player())));
            });
        }
    };
    return id;
}

void tick(double now) {
    if (!g_loaded) {
        if (!wd::player().valid()) return;
        loadSaved();
    }
    if (g_dirty) {
        g_dirty = false;
        if (ui::isOpen()) ui::refresh();
    }
    if (g_guards.empty()) return;
    if (now < g_nextThink) return;
    g_nextThink = now + 0.25;
    think(now);
}

}  // namespace bodyguards
