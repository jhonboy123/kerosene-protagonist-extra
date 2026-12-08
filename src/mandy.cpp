#include "wardrobe_look.h"

namespace mandy {
namespace {
constexpr uint32_t lucia = 0xD058819Fu;
util::Ini preferences;
bool pending = false;
double nextCheck = 0;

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

void loadLegacy() {
    preferences.load(path());
    if (preferences.geti("enabled", 0)) {
        auto file = preferences;
        file.seti("enabled", 0);
        save(file);
    }
    pending = hasBackup();
}
bool handOverLucia(Ped actor) {
    if(actor!=game::me() || storySkin::ownerOf(actor)!=lucia)return false;
    if(storySkin::hasLuciaSkin() && !storySkin::restore())return false;
    if(preferences.geti("enabled",0) || hasBackup() || preferences.geti("equipped",0)){
        auto file=preferences;
        file.seti("enabled",0);
        file.seti("equipped",0);
        file.set("previous.model","");
        file.set("previous.outfit","");
        file.seti("previous.customized",0);
        if(!save(file))return false;
    }
    pending=false;
    return true;
}
void tick(double now) {
    if (!pending || protagonist::inUse() || now < nextCheck || jobs::busy()) return;
    nextCheck = now + 3;
    const Ped actor = game::me();
    if (!game::exists(actor) || !CAM::IS_SCREEN_FADED_IN() || STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS() ||
        ENTITY::IS_ENTITY_DEAD(actor) || storySkin::ownerOf(actor) != lucia) return;
    jobs::post("Restore legacy outfit", [actor] {
        if (actor == game::me() && !protagonist::inUse() && storySkin::ownerOf(actor) == lucia && restore(actor)) {
            pending = false;
            util::notify("Previous story outfit restored");
        }
    });
}
}
