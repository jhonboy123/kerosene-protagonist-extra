#include "wardrobe_look.h"
#include <map>

namespace storySkin {
namespace {
using wardrobeLook::Kits;
struct OutfitRepair {
    Ped actor{};
    int scenario=0,attempts=0;
    double visibleSince=0,retryAt=0;
    double mismatchSince=0;
    uint32_t otherHead=0;
};
struct Skin {
    uint32_t owner;
    uint64_t base, model=0;
    Kits original, worn;
    Ped applied{}, attempted{}, checked{};
    uint32_t outfitPreset=0;
    uint64_t outfitRevision=0;
    OutfitRepair repair{};
};
// On Lucia, this shop hairstyle makes the game rebuild Vicki with Lucia's
// body. Her own long bob works with the same dye, clothing and accessories.
bool useCompatibleHair(uint32_t owner,uint64_t model,Kits& outfit) {
    if(owner!=0xD058819Fu || model!=0x63073D1EE4A0783Aull)return false;
    for(auto& piece:outfit)if(piece.category==0x864B03AEu && piece.id==0xD037834Bu) {
        piece.id=0x1E21FAA6u;
        return true;
    }
    return false;
}
void indexWornOutfit(Skin& s){
    s.outfitPreset=s.model ? wardrobeLook::coveringOutfit(s.model,s.worn) : 0;
    ++s.outfitRevision;
    s.repair={};
}
Skin heroes[]={{0x072B3FF4u,0xFBF1DAE41545B75Dull},{0xD058819Fu,0x6B13B6B43F959856ull}};
std::map<uint64_t,bool> femaleModels;
std::string changeError;
std::wstring path(){return util::dataDir()+L"story-skins.ini";}
std::string prefix(const Skin& s){return s.owner==heroes[0].owner?"jason.":"lucia.";}
void readFileOnce(){
    static bool loaded=false;
    if(loaded)return;
    loaded=true;
    util::Ini file;
    file.load(path());
    for(auto& s:heroes){
        const auto key=prefix(s), value=file.get(key+"model");
        if(value.size()!=16 || value.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)continue;
        if(wardrobeLook::decodeOutfit(file.get(key+"original"),s.original) && !s.original.empty() &&
           wardrobeLook::decodeOutfit(file.get(key+"outfit"),s.worn) && !s.worn.empty())
        {
            s.model=strtoull(value.c_str(),nullptr,16);
            useCompatibleHair(s.owner,s.model,s.worn);
            indexWornOutfit(s);
        }
    }
}
bool save(const Skin& s){
    util::Ini file;
    file.load(path());
    const auto key=prefix(s);
    file.set(key+"model",s.model?util::fmt("%016llX",s.model):"");
    file.set(key+"original",s.model?wardrobeLook::encodeOutfit(s.original):"");
    file.set(key+"outfit",s.model?wardrobeLook::encodeOutfit(s.worn):"");
    return file.save(path(),"# Kerosene story character appearances\n");
}
Skin* forOwner(uint32_t owner){
    for(auto& s:heroes)if(s.owner==owner)return &s;
    return nullptr;
}
// A scripted outfit can remove or replace the head without replacing the story ped.
// Compare the asset IDs, so clothing, hats and changes of wear state are independent.
uint32_t renderedPart(const Kits& kits,uint32_t slot) {
    auto part=std::find_if(kits.begin(),kits.end(),[slot](const auto& kit){return kit.category==slot;});
    return part==kits.end()?0:part->id;
}
uint32_t renderedHead(const Kits& kits){return renderedPart(kits,0x378AD10Cu);}
bool showsHeadReset(const Kits& rendered, uint32_t actual, uint32_t expected) {
    if (!expected || actual==expected) return false;
    // At the bed the game keeps the torso, legs and teeth but drops the head.
    // Wait for body geometry when the renderer is still populating the kit list.
    return actual || std::any_of(rendered.begin(),rendered.end(),[](const auto& kit){
        return kit.category==0x3817131Du || kit.category==0x44925BFDu || kit.category==0x96EDAE5Cu;
    });
}
bool originalBodyReturned(const Skin& skin,const Kits& rendered) {
    if(skin.model!=0x63073D1EE4A0783Aull)return false;
    unsigned changed=0;
    for(auto slot:{0xEA24B45Eu,0x3817131Du,0x44925BFDu}) {
        const auto initial=renderedPart(skin.original,slot),wanted=renderedPart(skin.worn,slot);
        if(initial && wanted && initial!=wanted && renderedPart(rendered,slot)==initial)++changed;
    }
    return changed>=2;
}

void checkRenderedAppearance(Skin& skin, Ped actor, double now) {
    auto& repair=skin.repair;
    const int scenario=vh::invoke<int>(0xAA78625DD2FA8E44ull,actor);
    if(repair.actor!=actor || repair.scenario!=scenario)repair={actor,scenario};
    if(now<repair.retryAt)return;
    const uint32_t expected = renderedHead(skin.worn);
    Kits rendered;
    if (!expected || !wardrobeLook::captureModelOutfit(actor, rendered)) {
        return;
    }
    const uint32_t actual = renderedHead(rendered);
    const bool bodyReset=originalBodyReturned(skin,rendered);
    if(actual==expected && !bodyReset) {
        repair.mismatchSince=0;
        if(!repair.visibleSince)repair.visibleSince=now;
        if(repair.attempts && now-repair.visibleSince>=2.0) {
            util::log("story skin: appearance stable, %zu/%zu exact outfit=%d scenario=%08X",
                rendered.size(),skin.worn.size(),wardrobeLook::same(rendered,skin.worn),scenario);
            repair.attempts=0;
        }
        wardrobeLook::primeStoryOutfit(actor,skin.model,skin.outfitRevision,skin.worn,now);
        return;
    }
    if (!bodyReset && !showsHeadReset(rendered,actual,expected)) return;
    repair.visibleSince=0;
    if(repair.attempts>=2)return;
    if(!repair.mismatchSince || repair.otherHead!=actual) {
        repair.otherHead=actual;
        repair.mismatchSince=now;
    }
    // Let a fully dressed intermediate actor settle. A missing head can be
    // repaired immediately. A repeated overwrite gets a single delayed retry.
    const double settle=repair.attempts ? 0.75 : (actual ? 0.22 : 0.0);
    if(now-repair.mismatchSince<settle)return;
    const auto model = skin.model;
    const auto revision=skin.outfitRevision;
    jobs::post("Restoring story outfit", [&skin, actor, model, revision, scenario, expected, actual, now] {
        if (game::me()!=actor || ownerOf(actor)!=skin.owner || skin.model!=model ||
            skin.outfitRevision!=revision || renderedHead(skin.worn)!=expected || STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS() ||
            ENTITY::IS_ENTITY_DEAD(actor) || !CAM::IS_SCREEN_FADED_IN()) return;
        wardrobeLook::Snapshot before;
        std::string why;
        if (!wardrobeLook::read(before,why) || before.ped!=actor || before.model!=model ||
            renderedHead(before.kits)!=actual ||
            !(showsHeadReset(before.kits,actual,expected) || originalBodyReturned(skin,before.kits))) return;
        Kits target = skin.worn;
        const bool changedHair=useCompatibleHair(skin.owner,model,target);
        ++skin.repair.attempts;
        const bool restored = wardrobeLook::restoreStoryOutfit(before,target,skin.outfitPreset,why);
        if(restored && changedHair && skin.outfitRevision==revision && skin.applied==actor) {
            skin.worn=target;
            indexWornOutfit(skin);
            save(skin);
        }
        const double finished=util::now();
        util::log("story skin: scripted outfit %08X -> %08X on %016llX: %s (%.0f ms)",actual,expected,model,
            restored ? "restored" : why.c_str(),(finished-now)*1000.0);
        if(skin.outfitRevision==revision && skin.repair.actor==actor && skin.repair.scenario==scenario)
            skin.repair.retryAt = finished + (restored ? 0.1 : 3.0);
    });
}
struct Donor {
    Ped actor{};
    ~Donor(){if(game::exists(actor) && actor!=game::me())game::deleteEntity(actor);}
    bool open(uint64_t model,Ped player){
        bool loaded=game::loadModel(model,6000);
        bool made=loaded && game::createPed(model,game::offset(player,2,2,0),game::heading(player),&actor);
        game::releaseModel(model);
        if(!made || !game::exists(actor) || actor==game::me()){actor={};return false;}
        ENTITY::SET_ENTITY_VISIBLE(actor,FALSE);
        ENTITY::SET_ENTITY_COLLISION(actor,FALSE,FALSE,FALSE);
        ENTITY::FREEZE_ENTITY_POSITION(actor,TRUE);
        return true;
    }
};
bool change(Skin& s,Ped actor,uint64_t model,const std::function<bool(Ped)>& prepare,bool resume,const Kits* selected=nullptr){
    const Ped controlled=game::me();
    const bool borrowed=actor!=controlled;
    if(ownerOf(actor)!=s.owner || (borrowed && game::basePed()!=actor))return false;
    Kits before;
    if(!wardrobeLook::captureModelOutfit(actor,before))return false;
    const bool wearsSaved=s.model && !s.worn.empty() && std::all_of(s.worn.begin(),s.worn.end(),[&](const auto& kit){
        return std::any_of(before.begin(),before.end(),[&](const auto& actual){return actual.packed()==kit.packed();});
    });
    if(wearsSaved && !borrowed){
        s.applied=actor;
        if(resume)return true;
    }
    if(!resume && !borrowed && model==s.base && !s.model && !selected)return !prepare || prepare(actor);
    Donor temporary;
    Ped source;
    if(!temporary.open(model,controlled))return false;
    source=temporary.actor;
    if(!PED::IS_PED_HUMAN(source)){
        changeError="This model needs a different skeleton";
        return false;
    }
    femaleModels[model] = !PED::IS_PED_MALE(source);
    if(prepare && !prepare(source))return false;
    Kits target;
    if(selected)target=*selected;
    else if(resume)target=s.worn;
    else if(model==s.base && !prepare && !s.original.empty())target=s.original;
    else {
        for(int i=0;i<50 && game::me()==controlled;++i){
            Ped outfitActor=borrowed && !prepare && game::modelOf(controlled)==model?controlled:source;
            if(wardrobeLook::captureModelOutfit(outfitActor,target))break;
            WAIT(40);
        }
    }
    if(target.empty() || game::me()!=controlled || ownerOf(actor)!=s.owner)return false;
    if(useCompatibleHair(s.owner,model,target))
        util::log("story skin: using Vicki's long bob on Lucia with the selected hair dye");
    std::string why;
    if(!wardrobeLook::transferLook(actor,source,target,why)){
        changeError=why;
        util::log("story skin: %08X %016llX rejected: %s",s.owner,model,why.c_str());
        return false;
    }
    if(borrowed && (controlled!=game::me() || !game::restoreBorrowed())){
        wardrobeLook::transferLook(actor,actor,before,why);
        return false;
    }
    if(game::me()!=actor || ownerOf(actor)!=s.owner)return false;
    if(!s.model || s.original.empty())s.original=before;
    s.model=model==s.base && !prepare && !selected?0:model;
    s.applied=s.model?actor:Ped{};
    s.attempted={};
    s.worn=target;
    indexWornOutfit(s);
    if(s.model)wardrobeLook::primeStoryOutfit(actor,s.model,s.outfitRevision,s.worn,util::now(),source);
    if(!save(s))util::notify("Appearance equipped. Could not save it for the next session.");
    util::log("story skin: owner=%08X profile=%08X model=%016llX parts=%zu resume=%d",
        s.owner,vh::invoke<uint32_t>(0x726FFB7950D1EB82ull),model,target.size(),resume);
    return true;
}
}

uint32_t ownerOf(Ped actor){
    if(!actor.valid())return 0;
    const auto actual=game::modelOf(actor);
    for(const auto& hero:heroes)if(actual==hero.base){
        const Entity record=vh::invoke<Entity>(0xCFF4391AEED220A9ull,hero.owner);
        if(record.valid() && PERSCHAR::_GET_PERSCHAR_PED_INDEX(record)==actor)return hero.owner;
    }
    return 0;
}
uint64_t appearance(Ped actor){
    readFileOnce();
    for(const auto& s:heroes)if(s.model && s.applied.valid() && s.applied==actor)return s.model;
    if(actor.valid() && actor==game::me()){
        auto* s=forOwner(ownerOf(actor));
        if(s && s->model && s->checked!=actor){
            Kits worn;
            if(wardrobeLook::captureModelOutfit(actor,worn)){
                s->checked=actor;
                if(wardrobeLook::same(worn,s->worn)){s->applied=actor;return s->model;}
            }
        }
    }
    return game::modelOf(actor);
}
const char* lastError(){return changeError.c_str();}
bool femaleAppearance(Ped actor, uint64_t model) {
    if (!game::exists(actor) || !model || appearance(actor) != model) return false;
    if (game::modelOf(actor) == model)
        return PED::IS_PED_HUMAN(actor) && !PED::IS_PED_MALE(actor);
    auto known = femaleModels.find(model);
    if (known != femaleModels.end()) return known->second;

    // A previous session may already have dressed the story ped. Its own sex still
    // belongs to the protagonist, so query a temporary instance of the visible model.
    Donor donor;
    if (!donor.open(model,actor) || game::modelOf(donor.actor) != model) return false;
    const bool female = PED::IS_PED_HUMAN(donor.actor) && !PED::IS_PED_MALE(donor.actor);
    femaleModels[model] = female;
    return female;
}
bool active(Ped actor){
    for(const auto& s:heroes)if(s.model && s.applied.valid() && s.applied==actor)return true;
    return false;
}
void wardrobeChanged(Ped actor){
    if(actor!=game::me())return;
    for(auto& s:heroes)if(s.model && s.applied==actor){
        Kits now;
        if(wardrobeLook::captureModelOutfit(actor,now) && !wardrobeLook::same(now,s.worn)){
            s.worn=std::move(now);
            indexWornOutfit(s);
            if(!save(s))util::notify("Could not save your updated story appearance.");
        }
        break;
    }
}
bool choose(uint32_t owner,Ped actor,uint64_t model,const std::function<bool(Ped)>& prepare){
    readFileOnce();
    changeError.clear();
    auto* s=forOwner(owner);
    return s && change(*s,actor,model,prepare,false);
}
bool restore(){
    auto* s=forOwner(ownerOf(game::me()));
    return s && s->model && change(*s,game::me(),s->base,{},false);
}
bool hasLuciaSkin(){readFileOnce();return heroes[1].model!=0;}
bool chooseOutfit(uint32_t owner,Ped actor,uint64_t model,const Kits& kits){
    readFileOnce();
    changeError.clear();
    auto* s=forOwner(owner);
    return s && !kits.empty() && change(*s,actor,model,{},false,&kits);
}
bool previousLucia(Ped actor,uint64_t& model,Kits& kits,bool& customized){
    readFileOnce();
    const auto& lucia=heroes[1];
    if(ownerOf(actor)!=lucia.owner || actor!=game::me())return false;
    customized=lucia.model!=0;
    model=customized?lucia.model:lucia.base;
    if(customized && lucia.applied!=actor){
        kits=lucia.worn;
        return !kits.empty();
    }
    return wardrobeLook::captureModelOutfit(actor,kits) && !kits.empty();
}
bool restoreLucia(Ped actor,uint64_t model,const Kits& kits,bool customized){
    auto& lucia=heroes[1];
    if(!chooseOutfit(lucia.owner,actor,model,kits))return false;
    if(customized)return save(lucia);
    lucia=Skin{lucia.owner,lucia.base};
    return save(lucia);
}
void tick(double now){
    static double next=0,stableSince=0;
    static Ped last{};
    static bool checkOnReturn=false;
    if(now<next || jobs::busy())return;
    next=now+0.5;
    readFileOnce();
    if(!heroes[0].model && !heroes[1].model){wardrobeLook::clearPreparedStoryOutfit();return;}
    const Ped actor=game::me();
    if(protagonist::inUse() && ownerOf(actor)==heroes[1].owner)return;
    if(!actor.valid() || !game::exists(actor) || STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS() ||
       ENTITY::IS_ENTITY_DEAD(actor) || !CAM::IS_SCREEN_FADED_IN()){
        last={};return;
    }
    if(last!=actor){
        wardrobeLook::clearPreparedStoryOutfit();
        last=actor;
        stableSince=now;
        checkOnReturn=true;
        if(auto* s=forOwner(ownerOf(actor)))s->attempted={};
        return;
    }
    if(now-stableSince<2.0)return;
    auto* s=forOwner(ownerOf(actor));
    if(!s || !s->model){wardrobeLook::clearPreparedStoryOutfit();return;}
    if(s->applied==actor && !checkOnReturn){
        next=now+1.0/60.0;
        checkRenderedAppearance(*s,actor,now);
        return;
    }
    if(s->attempted==actor)return;
    checkOnReturn=false;
    s->attempted=actor;
    jobs::post("Restoring story appearance",[s,actor]{
        if(game::me()!=actor){s->attempted={};return;}
        if(!change(*s,actor,s->model,{},true))
            util::notify("Could not restore the saved appearance. Select the model to retry.");
    });
}
}
