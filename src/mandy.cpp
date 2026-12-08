#include "wardrobe_look.h"

namespace mandy {
namespace {
constexpr uint32_t lucia = 0xD058819Fu;
constexpr uint64_t classicMandy = 0x95460BFDB3907738ull;
constexpr uint32_t classicOutfit = 0x8241E9C0u; // Denim shorts and cropped tank top, first authored variant.
constexpr uint64_t vickyModel = 0x63073D1EE4A0783Aull;
constexpr uint32_t vickyOutfit = 0xEFF6B078u; // Denim shorts and cropped tank top, first authored Vicki preset.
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
void report(const std::string& message) {
    status = message;
    util::notify("Mandy MOD: %s", message.c_str());
}
std::string selection() { return preferences.get("selection","mandy"); }
std::string selectionName() {
    const auto key=selection();
    if(key=="mandy")return "Classic Mandy";
    if(key=="vicky")return "Vicky";
    savedModels::Entry entry;
    return savedModels::find(key,entry)?entry.name:"Missing saved model";
}
void selectAppearance(const std::string& key) {
    auto file=preferences;
    file.set("selection",key);
    if(!save(file))return;
    if(enabled) {
        pending=true;
        requested=false;
        status="Waiting to apply selection";
    }
    ui::pop();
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
bool apply(Ped actor,const std::string& key,std::string& result) {
    uint64_t model=0;
    std::string name;
    wardrobeLook::Kits outfit;
    if(key=="mandy" || key=="vicky") {
        const bool mandy=key=="mandy";
        model=mandy?classicMandy:vickyModel;
        name=mandy?"Classic Mandy":"Vicky";
        if(!wardrobeLook::modelOutfit(model,mandy?classicOutfit:vickyOutfit,outfit) || outfit.empty()) {
            result=name+"'s outfit is unavailable";
            return false;
        }
    }else{
        savedModels::Entry entry;
        if(!savedModels::find(key,entry)){
            result="Saved model unavailable. Choose another model.";
            return false;
        }
        name=entry.name;
        model=entry.model;
        if(!wardrobeLook::decodeOutfit(entry.outfit,outfit) || outfit.empty()){
            result="Could not read the saved outfit for "+name;
            return false;
        }
    }
    result="Could not equip "+name+". Select Enable to retry.";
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
    if (!storySkin::chooseOutfit(lucia,actor,model,outfit)) return false;
    auto file = preferences;
    file.seti("equipped",1);
    if(!save(file))return false;
    result=name+" active on Lucia";
    return true;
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
    const int picker = ui::create("Select Model","model_changer");
    ui::get(picker).rebuild=[](ui::Menu& m) {
        const auto current=selection();
        auto add=[&](std::string key,const std::string& label,const std::string& description){
            m.action(label,description,[key]{selectAppearance(key);});
            if(key==current)m.val([]{return std::string("Selected");});
        };
        add("mandy","Classic Mandy","Mandy in her denim shorts and cropped tank top.");
        add("vicky","Vicky","Vicky in her denim shorts and cropped tank top.");
        for(const auto& [key,entry]:savedModels::entries())
            add(key,entry.name,"Saved model and outfit: "+peds::nameOf(entry.model));
    };
    ui::get(menu).rebuild=[picker](ui::Menu& m){
        m.action("Enable","Switch to Lucia and wear the selected model, including on the next launch.",[]{configure(true);})
        .action("Disable","Restore Lucia's previous appearance and turn off automatic activation.",[]{configure(false);})
        .info("Status","Current state of Mandy MOD.",[]{return status;})
        .link("Model",picker,"Choose Mandy, Vicky or a named outfit from Peds > Saved Models.")
        .val([name=selectionName()]{return name;});
    };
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
    const auto key=selection();
    pending=false;
    if(!jobs::post("Mandy MOD",[actor,activate,key]{
        if (activate!=enabled || game::me()!=actor || storySkin::ownerOf(actor)!=lucia) { pending=true; return; }
        std::string result;
        if(activate)apply(actor,key,result);
        else result=restore(actor)?"Disabled, previous appearance restored":"Could not restore Lucia. Select Disable to retry.";
        if (activate!=enabled || (activate && key!=selection())) { pending=true; return; }
        report(result);
    }))pending=true;
}
}
