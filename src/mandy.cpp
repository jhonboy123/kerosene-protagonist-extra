#include "wardrobe_look.h"

namespace mandy {
namespace {
constexpr uint32_t lucia = 0xD058819Fu;
constexpr uint64_t classicMandy = 0x95460BFDB3907738ull;
constexpr uint32_t classicOutfit = 0x8241E9C0u; // Denim shorts and cropped tank top, first authored variant.
util::Ini preferences;
bool enabled = false, pending = false, requested = false;
double requestedAt = 0, stableSince = 0, nextCheck = 0;
Ped lastActor{};
std::string status = "Disabled";

std::wstring path() { return util::dataDir() + L"mandy-mod.ini"; }
bool save(const util::Ini& next) {
    if (!next.save(path(), "# Kerosene Mandy MOD\n")) {
        util::notify("Mandy MOD: could not save preferences");
        return false;
    }
    preferences = next;
    return true;
}
bool hasBackup() { return !preferences.get("previous.outfit").empty(); }
void report(const char* message) {
    status = message;
    util::notify("Mandy MOD: %s", message);
}
void configure(bool on) {
    auto file = preferences;
    file.seti("enabled", on ? 1 : 0);
    if (!save(file)) return;
    enabled = on;
    pending = on || hasBackup();
    requested = false;
    lastActor = {};
    report(on ? "Waiting for Lucia" : pending ? "Restoring when Lucia is active" : "Disabled");
}
bool apply(Ped actor) {
    wardrobeLook::Kits classic;
    if (!wardrobeLook::modelOutfit(classicMandy, classicOutfit, classic)) {
        util::log("Mandy MOD: classic outfit missing from wardrobe indexes");
        return false;
    }
    if (!hasBackup()) {
        uint64_t model = 0;
        wardrobeLook::Kits kits;
        bool customized = false;
        if (!storySkin::previousLucia(actor,model,kits,customized)) return false;
        auto file = preferences;
        file.set("previous.model",util::fmt("%016llX",model));
        file.set("previous.outfit",wardrobeLook::encodeOutfit(kits));
        file.seti("previous.customized", customized ? 1 : 0);
        if (!save(file)) return false;
    }
    if (!storySkin::chooseOutfit(lucia,actor,classicMandy,classic)) return false;
    auto file = preferences;
    file.seti("equipped",1);
    return save(file);
}
bool restore(Ped actor) {
    const auto hex = preferences.get("previous.model");
    wardrobeLook::Kits kits;
    if (hex.size()!=16 || hex.find_first_not_of("0123456789ABCDEFabcdef")!=std::string::npos ||
        !wardrobeLook::decodeOutfit(preferences.get("previous.outfit"), kits) || kits.empty()) return false;
    const uint64_t model = strtoull(hex.c_str(),nullptr,16);
    if (!storySkin::restoreLucia(actor,model,kits,preferences.geti("previous.customized",0)!=0)) return false;
    auto file = preferences;
    file.set("previous.model","");
    file.set("previous.outfit","");
    file.seti("previous.customized",0);
    file.seti("equipped",0);
    return save(file);
}
}

int buildMenu() {
    preferences.load(path());
    enabled = preferences.geti("enabled",0)!=0;
    pending = enabled || hasBackup();
    status = enabled ? "Waiting for Lucia" : pending ? "Restoring when Lucia is active" : "Disabled";
    util::log("Mandy MOD: startup enabled=%d restorePending=%d",enabled,!enabled && pending);
    const int menu = ui::create("Mandy MOD","mandy_mod");
    ui::get(menu)
        .action("Enable","Switch to Lucia and wear classic Mandy, including on the next launch.",[]{configure(true);})
        .action("Disable","Restore Lucia's previous appearance and turn off automatic activation.",[]{configure(false);})
        .info("Status","Current state of Mandy MOD.",[]{return status;});
    return menu;
}
void tick(double now) {
    if (!pending || now<nextCheck || jobs::busy()) return;
    nextCheck = now + 0.25;
    const Ped actor = game::me();
    if (!game::exists(actor) || !CAM::IS_SCREEN_FADED_IN() || STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS() ||
        ENTITY::IS_ENTITY_DEAD(actor)) { lastActor={}; return; }
    if (actor!=lastActor) { lastActor=actor; stableSince=now; return; }
    if (now-stableSince<2) return;
    const auto owner = storySkin::ownerOf(actor);
    if (owner!=lucia) {
        if (!enabled) return;
        if (!requested) {
            requested=true;
            requestedAt=now;
            const bool accepted=vspawn::requestLucia();
            report(accepted ? "Requested Lucia" : "Select Lucia with the story character switch");
        } else if (now-requestedAt>15 && status=="Requested Lucia") {
            report("Select Lucia with the story character switch");
        }
        return;
    }
    const bool activate=enabled;
    pending=false;
    jobs::post("Mandy MOD",[actor,activate]{
        if (activate!=enabled || game::me()!=actor || storySkin::ownerOf(actor)!=lucia) { pending=true; return; }
        const bool ok=activate ? apply(actor) : restore(actor);
        if (activate!=enabled) { pending=true; return; }
        if (ok) report(activate ? "Classic Mandy active on Lucia" : "Disabled, previous appearance restored");
        else report(activate ? "Could not equip Mandy. Select Enable to retry." :
                               "Could not restore Lucia. Select Disable to retry.");
    });
}
}
