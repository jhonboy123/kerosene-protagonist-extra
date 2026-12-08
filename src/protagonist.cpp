#include "wardrobe_look.h"

namespace protagonist {
namespace {
using wardrobeLook::Kit;
using wardrobeLook::Kits;
constexpr uint32_t lucia = 0xD058819Fu;
constexpr uint64_t storyModel = 0x6B13B6B43F959856ull;
struct BodyChoice { const char* name; uint64_t model; uint32_t outfit; };
constexpr BodyChoice choices[] = {
    {"Vicky",0x63073D1EE4A0783Aull,0xEFF6B078u},
    {"Mandy",0x95460BFDB3907738ull,0x8241E9C0u}
};
util::Ini prefs;
Kits original,desired;
std::string status;
bool enabled=false, handover=false, invalidBackup=false;
int choice=0;
unsigned revision=0,failures=0;
Ped lastActor{};
double nextCheck=0;
Ped fittingPed{};
double nextPreviewSearch=0, nextPreviewApply=0;

bool fittingRoom(Ped actor) {
    return !ENTITY::IS_ENTITY_VISIBLE(actor) && INTERIOR::GET_INTERIOR_FROM_ENTITY(actor)!=0 &&
        !vh::invoke<BOOL>(0x5729033625EDA6F2ull) && game::dist(CAM::GET_FINAL_RENDERED_CAM_COORD(),game::coords(actor))<5.f;
}
bool fittingDouble(Ped actor,Ped ped) {
    return ped.valid() && ped!=actor && game::exists(ped) && game::modelOf(ped)==storyModel &&
        !PED::IS_PED_A_PLAYER(ped) && ENTITY::IS_ENTITY_VISIBLE(ped) && ENTITY::IS_ENTITY_ON_SCREEN(ped) &&
        ENTITY::IS_ENTITY_A_MISSION_ENTITY(ped) && ENTITY::GET_ENTITY_SCRIPT(ped)!=0 &&
        INTERIOR::GET_INTERIOR_FROM_ENTITY(actor)==INTERIOR::GET_INTERIOR_FROM_ENTITY(ped) &&
        game::dist(game::coords(actor),game::coords(ped))<0.7f;
}
Ped findFittingDouble(Ped actor) {
    // The wardrobe places its display actor almost on top of the hidden player.
    // Sampling from both sides lets the game return the display actor as nearest.
    const auto origin=game::coords(actor);
    for(auto offset:{Vector3{0,0,0},Vector3{.35f,0,0},Vector3{-.35f,0,0},Vector3{0,.35f,0},Vector3{0,-.35f,0}}){
        Vector3 p=origin;p.x+=offset.x;p.y+=offset.y;
        Entity candidate{};
        if(PED::GET_CLOSEST_PED(p,1.1f,TRUE,TRUE,reinterpret_cast<Any>(&candidate),TRUE,TRUE,TRUE,TRUE) &&
           fittingDouble(actor,candidate))return candidate;
    }
    return {};
}
void retainModel(uint64_t model) {
    // The title resolves NPC-only face and hair kits from their streamed model.
    // Recover the script's outstanding request across an in-process hot reload.
    static const char* key="Kerosene_ProtagonistBodyModel";
    char value[24]{};
    GetEnvironmentVariableA(key,value,sizeof(value));
    const uint64_t previous=strtoull(value,nullptr,16);
    if(previous!=model && (previous==choices[0].model || previous==choices[1].model))game::releaseModel(previous);
    if(model)game::loadModel(model,0);
    if(previous!=model)SetEnvironmentVariableA(key,model?util::fmt("%016llX",model).c_str():nullptr);
}
std::wstring path(){return util::dataDir()+L"protagonist-mod.ini";}
bool write(util::Ini next) {
    if(!next.save(path(),"# Kerosene Protagonist Mod\n")){
        status="Could not save preferences";util::notify("%s",status.c_str());return false;
    }
    prefs=next;return true;
}
Kits bodyOf(const Kits& all) {
    Kits body;
    for(auto k:all)if(wardrobeLook::protagonistBodySlot(k.category))body.push_back(k);
    return body;
}
bool complete(const Kits& body) {
    for(auto slot:{0x378AD10Cu,0xEA24B45Eu,0x3817131Du,0x44925BFDu})
        if(std::none_of(body.begin(),body.end(),[&](const Kit& k){return k.category==slot;}))return false;
    return true;
}
bool matches(const Kits& current,const Kits& target) {
    if(target.empty())return false;
    size_t count=0;
    for(const auto& k:current)if(wardrobeLook::protagonistBodySlot(k.category)){
        ++count;
        if(std::none_of(target.begin(),target.end(),[&](const Kit& wanted){
            return wanted.id==k.id && wanted.category==k.category && k.state==wanted.state;
        }))return false;
    }
    return count==target.size();
}
bool storeOriginal(const Kits& parts) {
    // Keep categories even if the corresponding item is not streamed after a relaunch.
    std::string packed;
    for(const auto& k:parts)packed+=util::fmt("%08X%016llX,",k.category,k.packed());
    auto next=prefs;next.set("original",packed);next.seti("shape_backup",1);
    if(!write(next))return false;
    original=parts;
    return true;
}
void configure(bool on,int selected) {
    if(invalidBackup){util::notify("Cannot read the original body in protagonist-mod.ini");return;}
    auto next=prefs;next.seti("enabled",on);next.seti("body",selected);
    if(!write(next))return;
    if(on && !enabled)handover=true;
    choice=selected;enabled=on;desired.clear();++revision;failures=0;nextCheck=nextPreviewApply=0;
    status=on?"Waiting for Lucia":original.empty()?"Disabled":"Restoring Lucia";
}
}

bool inUse(){return enabled || !original.empty();}
int activeBody(){
    return enabled && storySkin::ownerOf(game::me())==lucia ? choice : -1;
}
bool keepBodyForOutfit(const wardrobeLook::Snapshot& actor,Kits& pieces,bool cosmetics) {
    if(actor.ped!=game::me() || activeBody()<0 || actor.model!=storyModel)return true;
    if(handover || desired.empty() || !matches(actor.kits,desired))return false;
    // A story outfit also contains Lucia-specific base layers, no-draw kits
    // and grooming. Dress the existing appearance with its clothing and props.
    const auto editable=[&](const Kit& k){
        if(cosmetics && wardrobeLook::mirrorSlot(k.category))return true;
        return !wardrobeLook::protagonistBodySlot(k.category) && wardrobeLook::isGarment(actor.model,k);
    };
    pieces.erase(std::remove_if(pieces.begin(),pieces.end(),[&](const Kit& k){return !editable(k);}),pieces.end());
    for(const auto& k:actor.kits)if(!editable(k))pieces.push_back(k);
    return true;
}
static const char* fitnessKey(int body,physique::Axis axis) {
    if(axis==physique::Axis::Muscle)return body==0?"vicky_muscle":"mandy_muscle";
    return body==0?"vicky_fat":"mandy_fat";
}
int fitnessLevel(int body,physique::Axis axis){
    if(body<0 || body>1)return -1;
    const int level=prefs.geti(fitnessKey(body,axis),-1);
    return level>=0 && level<=(axis==physique::Axis::Muscle?4:3)?level:-1;
}

static uint64_t originalShape() {
    const auto kit=std::find_if(original.begin(),original.end(),[](const Kit& k){return k.category==0x1E047664u;});
    return kit==original.end()?0:kit->packed();
}
std::vector<int> fitnessOptions(int body,physique::Axis axis) {
    const auto other=axis==physique::Axis::Muscle?physique::Axis::Fat:physique::Axis::Muscle;
    return physique::luciaLevels(originalShape(),axis,fitnessLevel(body,other));
}

void changeFitness(int body,physique::Axis axis,int level) {
    const bool muscle=axis==physique::Axis::Muscle;
    const char* name=muscle?"Muscle":"Body Fat";
    const Ped actor=game::me();
    if(activeBody()!=body || body<0 || level < -1 || level>(muscle?4:3) || handover || desired.empty())
        return util::notify("Wait for the selected appearance and reopen %s",name);
    const auto ticket=revision;
    const auto current=[&]{return ticket==revision && actor==game::me() && activeBody()==body &&
        CAM::IS_SCREEN_FADED_IN() && !STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS() && !ENTITY::IS_ENTITY_DEAD(actor);};
    wardrobeLook::Snapshot before;
    std::string why;
    if(!current() || !wardrobeLook::read(before,why) || !matches(before.kits,desired))
        return util::notify("Wait for the current appearance to finish loading");
    const int weight=muscle?fitnessLevel(body,physique::Axis::Fat):level;
    const int strength=muscle?level:fitnessLevel(body,physique::Axis::Muscle);
    const bool custom=weight>=0 || strength>=0;
    const uint64_t shape=custom?physique::luciaFitnessShape(originalShape(),strength,weight):0;
    if(custom && !shape)return util::notify("No matching shape at the other setting's current level");
    // Only removing the last override returns the entire authored donor body.
    Kits wanted=custom?desired:Kits{};
    const auto& option=choices[body];
    if(!wardrobeLook::fitProtagonistBody(before,option.model,option.outfit,wanted,current,why,shape) || !current())
        return util::notify("%s: %s",name,why.empty()?"Appearance changed during fitting":why.c_str());
    auto next=prefs;next.seti(fitnessKey(body,axis),level);
    if(!write(next))return;
    desired=std::move(wanted);++revision;nextCheck=nextPreviewApply=0;
    util::log("Physique: %s muscle=%d fat=%d shape=%08X, %zu body pieces verified",option.name,strength,weight,uint32_t(shape),desired.size());
    util::notify("%s: %s %s",option.name,name,level<0?"restored":"applied");
}
int buildMenu() {
    prefs.load(path());
    choice=prefs.geti("body",0)==1?1:0;
    enabled=prefs.geti("enabled",0)!=0;
    const auto saved=prefs.get("original");
    for(const auto& word:util::split(saved,','))if(!word.empty()){
        if(word.size()!=24 || word.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos){invalidBackup=true;break;}
        const auto slot=uint32_t(strtoul(word.substr(0,8).c_str(),nullptr,16));
        const auto bits=strtoull(word.c_str()+8,nullptr,16);
        // Versions through .18 also saved the story actor's hair, brows and lashes.
        // Leave those slots under the mirror's control, including when disabling.
        if(wardrobeLook::groomingSlot(slot) && uint32_t(bits))continue;
        if(!wardrobeLook::protagonistBodySlot(slot) || !uint32_t(bits)){invalidBackup=true;break;}
        original.push_back({uint32_t(bits),uint32_t(bits>>32),slot,0});
    }
    if(!saved.empty() && !complete(original))invalidBackup=true;
    if(invalidBackup){original.clear();enabled=false;}
    handover=enabled;
    status=invalidBackup?"Invalid original body":enabled?"Waiting for Lucia":original.empty()?"Disabled":"Restoring Lucia";
    const int menu=ui::create("Protagonist Mod","player");
    ui::get(menu).rebuild=[](ui::Menu& m){
        for(int i=0;i<2;++i){
            m.action(choices[i].name,"Use this appearance with Lucia's story clothes and accessories.",[i]{configure(true,i);});
            if(enabled && i==choice)m.val([i]{return std::string(status==choices[i].name?"Active":"Requested");});
        }
        m.action("Disable","Return to Lucia's appearance in her current clothes.",[]{configure(false,choice);});
        m.info("Status","Current body and wardrobe state.",[]{return status;});
    };
    return menu;
}
void tick(double now) {
    if(!inUse())return;
    if(now<nextCheck || jobs::busy())return;
    // Native wardrobe selections can replace the whole appearance between frames.
    nextCheck=now+0.033;
    const Ped actor=game::me();
    if(!actor.valid() || !game::exists(actor) || !CAM::IS_SCREEN_FADED_IN() ||
       STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS() || ENTITY::IS_ENTITY_DEAD(actor) ||
       storySkin::ownerOf(actor)!=lucia){
        lastActor={};status="Waiting for story Lucia";return;
    }
    if(actor!=lastActor){lastActor=actor;nextCheck=now+0.65;failures=0;return;}
    Kits current;
    if(!wardrobeLook::captureModelOutfit(actor,current) || current.empty())return;
    if(original.empty() && !complete(bodyOf(current)))return;
    const auto& previewBody=enabled?desired:original;
    bool playerReady=enabled && !handover && matches(current,desired);
    if(!previewBody.empty() && (playerReady || !enabled)){
        if(!fittingRoom(actor))fittingPed={};
        else {
            if(!fittingDouble(actor,fittingPed) && now>=nextPreviewSearch){
                fittingPed=findFittingDouble(actor);nextPreviewSearch=now+0.35;
            }
            Kits preview;
            if(now>=nextPreviewApply && fittingDouble(actor,fittingPed) &&
               wardrobeLook::captureModelOutfit(fittingPed,preview) && !matches(preview,previewBody)){
                const auto ped=fittingPed;
                const auto ticket=revision;
                jobs::post("Wardrobe preview",[actor,ped,ticket]{
                    const auto valid=[&]{return revision==ticket && game::me()==actor && storySkin::ownerOf(actor)==lucia &&
                        CAM::IS_SCREEN_FADED_IN() && !STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS() &&
                        fittingRoom(actor) && fittingDouble(actor,ped);};
                    if(!valid())return;
                    const auto& option=choices[choice];
                    std::string why;
                    bool ok=wardrobeLook::fitWardrobePreview(ped,enabled?option.model:storyModel,
                        enabled?option.outfit:0,enabled?desired:original,valid,why);
                    if(!valid())return;
                    util::log("Wardrobe preview: %s (%s)",enabled?option.name:"Lucia",ok?"verified":why.c_str());
                    nextPreviewApply=util::now()+(ok || why=="Wardrobe is changing"?.05:1.);
                });
                return;
            }
        }
    }
    if(playerReady){status=choices[choice].name;failures=0;return;}
    const auto ticket=revision;
    jobs::post("Protagonist body",[actor,ticket]{
        const auto current=[&]{return revision==ticket && game::me()==actor && storySkin::ownerOf(actor)==lucia &&
            !STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS() && CAM::IS_SCREEN_FADED_IN() && !ENTITY::IS_ENTITY_DEAD(actor);};
        if(!current())return;
        if(enabled && handover){
            if(!mandy::handOverLucia(actor)){status="Waiting to restore the story wardrobe";nextCheck=util::now()+3;return;}
            handover=false;
        }
        wardrobeLook::Snapshot before;std::string why;
        if(!current() || !wardrobeLook::read(before,why) || before.model!=storyModel)return;
        auto worn=bodyOf(before.kits);
        if(original.empty() && !complete(worn))return;
        if(!original.empty() && !prefs.geti("shape_backup",0)){
            // Version .13 left the regional controls on Lucia even with a donor equipped.
            auto upgraded=original;
            for(const auto& k:worn)if(wardrobeLook::regionalShapeSlot(k.category))upgraded.push_back(k);
            if(!storeOriginal(upgraded))return;
        }
        if(enabled && original.empty() && !storeOriginal(worn))return;
        const auto& option=choices[choice];
        Kits wanted=enabled?desired:original;
        uint64_t shape=0;
        if(enabled && wanted.empty()){
            const int muscle=fitnessLevel(choice,physique::Axis::Muscle), fat=fitnessLevel(choice,physique::Axis::Fat);
            if(muscle>=0 || fat>=0){
                shape=physique::luciaFitnessShape(originalShape(),muscle,fat);
                if(!shape){status="Waiting for body shape data";nextCheck=util::now()+1;return;}
            }
        }
        bool ok=matches(before.kits,wanted) || wardrobeLook::fitProtagonistBody(before,
            enabled?option.model:storyModel,enabled?option.outfit:0,wanted,current,why,shape);
        if(!current())return;
        if(ok && enabled){retainModel(option.model);desired=std::move(wanted);status=option.name;}
        else if(ok){if(!storeOriginal({}))return;retainModel(0);desired.clear();status="Disabled";}
        else status=why;
        if(ok || !failures){
            const auto& body=ok?(enabled?desired:wanted):worn;
            const size_t controls=std::count_if(body.begin(),body.end(),[](const Kit& k){return wardrobeLook::regionalShapeSlot(k.category);});
            util::log("Protagonist Mod: %s (%zu body pieces, %zu regional controls, %zu other pieces, story actor %016llX)",
                status.c_str(),body.size(),controls,before.kits.size()-worn.size(),before.model);
        }
        failures=ok?0:std::min(5u,failures+1);
        if(!ok && why=="Wardrobe is changing")failures=0;
        nextCheck=util::now()+((ok || !failures)?0.033:double(1u<<failures));
    });
}
}
