#include "wardrobe_look.h"
#include "wardrobe_presets.h"
#include <map>
#include <memory>

namespace wardrobeLook {
namespace {
constexpr size_t kMaxKits = 1024;
static_assert(sizeof(Kit) == 16);
std::map<uint32_t, std::string> garmentCategories;
Ped privateWardrobePed;
Ped dressingPed;
Ped previewPed;

bool copyBytes(uintptr_t from, void* to, size_t count) {
    SIZE_T copied = 0;
    return from && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(from), to, count, &copied)
        && copied == count;
}

bool readKits(Ped ped, Kits& kits) {
    // Managed array of rendered kit records. Take a copy before another native
    // or a fiber yield gives the game's GC a chance to move the array.
    const auto arr = vh::invoke<uintptr_t>(0x21657BA953693A3Bull, ped);
    uint32_t meta[3]{};
    if (!arr || arr > UINTPTR_MAX - 0x28 || !copyBytes(arr + 8, meta, sizeof(meta)) ||
        meta[0] > meta[1] || meta[0] > kMaxKits || meta[2] != sizeof(Kit)) return false;
    Kits copy(meta[0]);
    if (!copy.empty() && !copyBytes(arr + 0x28, copy.data(), copy.size() * sizeof(Kit))) return false;
    copy.erase(std::remove_if(copy.begin(), copy.end(), [](const Kit& k) { return !k.id; }), copy.end());
    kits.swap(copy);
    return true;
}

std::vector<uint64_t> sorted(const Kits& kits) {
    std::vector<uint64_t> out;
    out.reserve(kits.size());
    for (const auto& k : kits) out.push_back(k.packed());
    std::sort(out.begin(), out.end());
    return out;
}

// A story actor can wear an NPC's face while its inventory still belongs to
// Lucia. The head kit identifies the catalogue needed to rebuild that outfit.
struct BodyPreset {
    uint64_t model = 0;
    uint32_t outfit = 0;
};
BodyPreset bodyPreset(const Kits& kits) {
    for (const auto& k : kits) {
        if (k.id == 0xE76EE9CCu) return {0x63073D1EE4A0783Aull,0xEFF6B078u};
        if (k.id == 0xDA41B1AEu || k.id == 0x9342C964u) return {0x95460BFDB3907738ull,0x8241E9C0u};
    }
    return {};
}

class Collection {
    uint32_t handle = vh::invoke<uint32_t>(0xF3C87E2F9F2FF6B1ull);
public:
    Collection() = default;
    explicit Collection(uint32_t existing) : handle(existing) {}
    Collection(const Collection&) = delete;
    Collection& operator=(const Collection&) = delete;
    ~Collection() { if (valid()) vh::invoke<void>(0x8D7FC24751107432ull, handle); }
    bool valid() const { return (handle & 0xFFFFu) != 0xFFFFu; }
    uint32_t id() const { return handle; }
    uint32_t release() { const auto owned=handle; handle=0xFFFFu; return owned; }
    void swapHandle(Collection& other) { std::swap(handle,other.handle); }
    bool preparePreset(uint64_t model,uint32_t preset,const Kits& target) {
        return valid() && preset && vh::invoke<bool>(0x3E3C457F9E0D201Bull,handle,preset,model) && reconcile(target);
    }
    Ped resolvedPed;
    std::map<uint32_t,Ped> itemSources;
    bool insert(const Kit& piece) {
        if(!valid() || !piece.id)return false;
        if(vh::invoke<bool>(0x702229C7017811F7ull,handle,piece.packed()))return true;
        std::vector<uint32_t> states;
        wardrobe::presets::states(piece.id,states);
        states.push_back(baseState);
        for(auto state:states) {
            if(state==piece.state)continue;
            if(vh::invoke<bool>(0x702229C7017811F7ull,handle,(uint64_t(state)<<32)|piece.id))
                return vh::invoke<bool>(0xE06C2F161AC98A65ull,handle,piece.packed());
        }
        auto source=itemSources.find(piece.id);
        const auto ped=source!=itemSources.end()?source->second:resolvedPed;
        if(!ped.valid())return false;
        vh::invoke<bool>(0x445E49C55E96BD9Eull,handle,piece.packed(),ped,0u);
        return vh::invoke<bool>(0xE06C2F161AC98A65ull,handle,piece.packed());
    }
    bool contents(Kits& pieces) const {
        pieces.clear();
        alignas(16) uintptr_t output[4]{};
        if(!vh::invoke<bool>(0x279EBA5C6B88DD2Full,handle,output,1u))return true;
        uint32_t head[3]{};
        if(!output[0] || !copyBytes(output[0]+8,head,sizeof(head)) || head[0]>kMaxKits || head[0]>head[1] || head[2]!=8)return false;
        std::vector<uint64_t> pairs(head[0]);
        if(!pairs.empty() && !copyBytes(output[0]+0x28,pairs.data(),pairs.size()*8))return false;
        for(auto packed:pairs)pieces.push_back({uint32_t(packed),uint32_t(packed>>32),0,0});
        return true;
    }
    bool reconcile(const Kits& wanted) {
        Kits existing;
        if(!contents(existing))return false;
        for(const auto& old:existing) {
            const auto next=std::find_if(wanted.begin(),wanted.end(),[&](const Kit& k){return k.id==old.id;});
            if(next==wanted.end())vh::invoke<void>(0x015459341C6A1F83ull,handle,old.id);
            else if(next->state!=old.state)vh::invoke<bool>(0xE06C2F161AC98A65ull,handle,next->packed());
        }
        for(const auto& piece:wanted)
            if(std::none_of(existing.begin(),existing.end(),[&](const Kit& k){return k.id==piece.id;}))insert(piece);
        return contents(existing) && same(existing,wanted);
    }
    bool copyWorn(Ped source,const Kits& wanted) {
        if(!valid())return false;
        for(auto copy:{0xB50C7619AE6B8700ull,0xC4A66B60B1AB2291ull}) {
            if(vh::invoke<bool>(copy,source,handle) && reconcile(wanted))return true;
        }
        return false;
    }
    bool prepare(const Snapshot& before,const Kits& wanted,Ped source={}) {
        resolvedPed=source;
        if(!source.valid())source=before.ped;
        if(!valid())return false;
        if(copyWorn(source,wanted))return true;
        Kits have;
        if(!contents(have))return false;
        std::vector<uint32_t> tried;
        for(const auto& item:wanted) {
            if(std::any_of(have.begin(),have.end(),[&](const Kit& k){return k.id==item.id;}))continue;
            for(const auto& texture:bodyTextures(genitals))if(texture.item==item.id && texture.outfit)
                vh::invoke<bool>(0x3E3C457F9E0D201Bull,handle,texture.outfit,util::modelKey(texture.donor));
            auto source=coveringOutfit(before.model,Kits{item});
            if(!source || std::find(tried.begin(),tried.end(),source)!=tried.end())continue;
            tried.push_back(source);
            vh::invoke<bool>(0x3E3C457F9E0D201Bull,handle,source,before.model);
        }
        if(reconcile(wanted))return true;
        if(contents(have)){
            std::string missing;
            for(const auto& k:wanted)
                if(std::none_of(have.begin(),have.end(),[&](const Kit& v){return v.packed()==k.packed();}))
                    missing+=util::fmt(" %08X:%08X",k.id,k.state);
            util::log("wardrobe: prepare %016llX have=%zu want=%zu missing=%s",before.model,have.size(),wanted.size(),missing.c_str());
        }
        return false;
    }
    bool wear(const Snapshot& actor, bool& pending) {
        pending = false;
        if (!valid() || !isCurrent(actor)) return false;
        bool ok = vspawn::wearCollection(actor.ped, handle, pending, [&actor]{ return isCurrent(actor); });
        if (pending) handle = 0xFFFFu; // the async streamer may still reference the handle
        return ok;
    }
};

// Keep one exact collection copied from the dressed player. Ownership passes to the
// worker before the first yield. A process-local receipt lets a hot reload retire
// an idle copy on the game thread, where it is safe to call wardrobe natives.
const std::string& receiptName() {
    static const std::string name=util::fmt("Kerosene_StoryOutfit_%lu",GetCurrentProcessId());
    return name;
}
std::string receiptFor(uint32_t handle,const Kits& kits) {
    std::string receipt=util::fmt("%08X",handle);
    for(auto packed:sorted(kits))receipt+=util::fmt("%016llX",packed);
    return receipt;
}
struct PreparedStoryOutfit {
    uint32_t handle=0xFFFFu;
    Ped actor{};
    uint64_t model=0, revision=0;
    double retryAt=0;
    void clear() {
        if(handle!=0xFFFFu) {
            Collection old(handle);
            handle=0xFFFFu;
            SetEnvironmentVariableA(receiptName().c_str(),nullptr);
        }
        actor={}; model=revision=0; retryAt=0;
    }
};
PreparedStoryOutfit prepared;
bool rememberPrepared(Collection& copy,const Kits& target) {
    if(prepared.handle!=0xFFFFu || !copy.valid())return false;
    if(!SetEnvironmentVariableA(receiptName().c_str(),receiptFor(copy.id(),target).c_str()))return false;
    prepared.handle=copy.release();
    return true;
}
bool takePrepared(const Snapshot& actor,const Kits& target,Collection& out) {
    if(prepared.handle==0xFFFFu || prepared.actor!=actor.ped || prepared.model!=actor.model)return false;
    Collection copy(prepared.handle);
    prepared.handle=0xFFFFu;
    SetEnvironmentVariableA(receiptName().c_str(),nullptr);
    Kits contents;
    if(!copy.contents(contents) || !same(contents,target))return false;
    out.swapHandle(copy);
    return true;
}

} // namespace

AppearanceSource::~AppearanceSource(){if(ped.valid() && ped!=game::me() && game::exists(ped))game::deleteEntity(ped);}
bool AppearanceSource::open(uint64_t model,const Snapshot& actor) {
    if(!isCurrent(actor))return false;
    if(!game::loadModel(model,3000)){game::releaseModel(model);return false;}
    bool ok=game::createPed(model,game::offset(actor.ped,0,3,0),game::heading(actor.ped),&ped);
    game::releaseModel(model);
    if(!ok || !ped.valid() || ped==actor.ped || ped==game::me()){ped={};return false;}
    ENTITY::SET_ENTITY_VISIBLE(ped,FALSE);
    ENTITY::SET_ENTITY_COLLISION(ped,FALSE,FALSE,FALSE);
    ENTITY::FREEZE_ENTITY_POSITION(ped,TRUE);
    for(int frame=0;frame<16 && isCurrent(actor);++frame) {
        Kits loaded;if(readKits(ped,loaded) && !loaded.empty())return true;
        WAIT(0);
    }
    return false;
}

namespace {
bool automaticFit(uint32_t category,uint32_t state) {
    switch(category) {
        case 0x864B03AEu: return state==baseState || state==0xB411D8DFu || state==0x612D31EAu; // hair under headwear
        case 0x1D4C528Au: return state==baseState || state==0xD17AD9ADu; // legwear
        case 0xD7C6BADDu: return state==baseState || state==0x1E2F0834u; // footwear
        default: return false;
    }
}

bool fitsAsRequested(const Kit& rendered,const Kit& requested) {
    if(requested.category && requested.category!=rendered.category)return false;
    // The hoodie and leggings outfit requests this shoe state; the renderer
    // fits the same shoe under the leggings using its tucked state.
    if(rendered.category==0xD7C6BADDu && rendered.state==0x1E2F0834u && requested.state==0x209251C0u)return true;
    return automaticFit(rendered.category,rendered.state) && automaticFit(rendered.category,requested.state);
}

// Some NPC garments are visible on the player but the game's copy operation
// omits them. Starting with their authored bundle keeps their model bindings.
bool prepareFromGarmentBundle(Collection& result,const Snapshot& actor,const Kits& wanted,
                             std::map<uint64_t,std::unique_ptr<AppearanceSource>>& donors) {
    Kits have;
    if(!result.contents(have))return false;
    std::vector<uint32_t> missing;
    for(const auto& item:wanted) {
        if(std::any_of(have.begin(),have.end(),[&](const Kit& k){return k.packed()==item.packed();}))continue;
        if(isGarment(actor.model,item))missing.push_back(item.id);
    }
    if(missing.empty())return false;
    const auto source=findOutfitSource(0,missing);
    if(!source.model)return false;
    auto donor=donors.find(source.model);
    if(donor==donors.end()){
        auto owner=std::make_unique<AppearanceSource>();
        if(!owner->open(source.model,actor))return false;
        donor=donors.emplace(source.model,std::move(owner)).first;
    }
    Collection candidate;
    candidate.itemSources=result.itemSources;
    candidate.resolvedPed=actor.ped;
    for(auto id:missing)candidate.itemSources[id]=donor->second->ped;
    if(!candidate.preparePreset(source.model,source.outfit,wanted))return false;
    result.swapHandle(candidate);
    util::log("wardrobe: prepared %zu exact pieces from garment bundle %08X",wanted.size(),source.outfit);
    return true;
}

bool observe(const Snapshot& before, const Kits& target,const Kits& optional={},bool allowCoverage=false) {
    // The streamer can complete before the render-side layer list updates.
    for (int attempt = 0; attempt < 16 && isCurrent(before); ++attempt) {
        Kits now;
        if (readKits(before.ped,now)) {
            if(same(now,target))return true;
            if(allowCoverage) {
                bool covered=coversGroin(before,now);
                for(auto& k:now) {
                    const bool hidden=covered && k.state==genitalHidden;
                    if(!hidden && !automaticFit(k.category,k.state))continue;
                    auto match=std::find_if(target.begin(),target.end(),[&](const Kit& wanted){return wanted.id==k.id;});
                    if(match!=target.end() && (hidden || fitsAsRequested(k,*match)))k.state=match->state;
                }
                if(same(now,target))return true;
            }
            if(!optional.empty()) {
                Kits accounted=now;
                for(const auto& item:optional)
                    if(std::none_of(now.begin(),now.end(),[&](const Kit& live){return live.id==item.id;}))accounted.push_back(item);
                if(same(accounted,target))return true;
            }
        }
        if (attempt != 15) WAIT(0);
    }
    return false;
}


}

void clearPreparedStoryOutfit() {
    static bool first=true;
    if(first) {
        first=false;
        const auto key=receiptName().c_str();
        const DWORD size=GetEnvironmentVariableA(key,nullptr,0);
        if(size>24 && size<=9+kMaxKits*16) {
            std::vector<char> receipt(size);
            if(GetEnvironmentVariableA(key,receipt.data(),size)==size-1) {
                std::string saved(receipt.data());
                Collection old(static_cast<uint32_t>(strtoul(saved.substr(0,8).c_str(),nullptr,16)));
                Kits actual;
                if(!old.valid() || !old.contents(actual) || receiptFor(old.id(),actual)!=saved)old.release();
            }
        }
        if(size)SetEnvironmentVariableA(key,nullptr);
    }
    prepared.clear();
}
void primeStoryOutfit(Ped actor,uint64_t model,uint64_t revision,const Kits& wanted,double now,Ped appearanceSource) {
    if(prepared.actor!=actor || prepared.model!=model || prepared.revision!=revision) {
        clearPreparedStoryOutfit();
        prepared.actor=actor; prepared.model=model; prepared.revision=revision;
    }
    if(prepared.handle!=0xFFFFu || now<prepared.retryAt)return;
    prepared.retryAt=now+3.0;
    Collection copy;
    if(!copy.valid())return;
    for(auto copyNative:{0xB50C7619AE6B8700ull,0xC4A66B60B1AB2291ull}) {
        const Ped source=appearanceSource.valid()?appearanceSource:actor;
        if(!vh::invoke<bool>(copyNative,source,copy.id()) || !copy.reconcile(wanted))continue;
        if(rememberPrepared(copy,wanted))util::log("story skin: prepared %zu outfit pieces",wanted.size());
        return;
    }
}

bool isCurrent(const Snapshot& snapshot) {
    return getGameVersion() == KEROSENE_GAME_BUILD && snapshot.model &&
        (snapshot.ped == game::me() || snapshot.ped == privateWardrobePed || snapshot.ped == dressingPed || snapshot.ped == previewPed) &&
        snapshot.ped.valid() && game::exists(snapshot.ped) && storySkin::appearance(snapshot.ped) == snapshot.model;
}

static bool readActor(Ped actor,Snapshot& result, std::string& why) {
    result = {};
    why.clear();
    Snapshot current;
    if (getGameVersion() != KEROSENE_GAME_BUILD) { why = "Unsupported game build"; return false; }
    current.ped = actor;
    if (!game::exists(current.ped)) { why = "No active character"; return false; }
    current.model = storySkin::appearance(current.ped);
    if (!current.model || !readKits(current.ped, current.kits) || !isCurrent(current)) {
        why = "This model's rendered outfit could not be read";
        return false;
    }
    result = std::move(current);
    return true;
}

bool read(Snapshot& result,std::string& why){return readActor(game::me(),result,why);}
bool captureModelOutfit(Ped actor,Kits& kits) {
    return getGameVersion()==KEROSENE_GAME_BUILD && game::exists(actor) && readKits(actor,kits) && !kits.empty();
}
std::string encodeOutfit(const Kits& kits) {
    std::string out = "v2:";
    for (const auto& kit : kits) out += util::fmt("%016llX,", kit.packed());
    return out;
}
bool decodeOutfit(const std::string& encoded, Kits& kits) {
    if (encoded.compare(0, 3, "v2:") != 0) return false;
    Kits parsed;
    for (const auto& word : util::split(encoded.substr(3), ',')) {
        if (word.empty()) continue;
        if (word.size() > 16 || word.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return false;
        const auto bits = strtoull(word.c_str(), nullptr, 16);
        if (!uint32_t(bits) || parsed.size() >= kMaxKits) return false;
        parsed.push_back(unpack(bits));
    }
    kits.swap(parsed);
    return true;
}
bool dressModel(Ped actor, uint64_t model, const Kits& kits, std::string& why) {
    if (dressingPed.valid() || !game::exists(actor) || storySkin::appearance(actor) != model) {
        why = "The target model is unavailable";
        return false;
    }
    dressingPed = actor;
    struct Release { ~Release() { dressingPed = {}; } } release;
    const Ped player = game::me();
    Snapshot before;
    for (int attempt = 0; attempt < 50 && game::me() == player && game::exists(actor); ++attempt) {
        if (readActor(actor, before, why) && before.model == model && (!before.kits.empty() || kits.empty())) {
            if (!apply(before, kits, why, true)) return false;
            wardrobe::savedLookApplied(before);
            return true;
        }
        WAIT(40);
    }
    why = "The model's outfit did not finish loading";
    return false;
}
bool reread(const Snapshot& actor,Snapshot& result,std::string& why){
    return isCurrent(actor) && readActor(actor.ped,result,why);
}

bool same(const Kits& left, const Kits& right) {
    return left.size() == right.size() && sorted(left) == sorted(right);
}
bool coversGroin(const Snapshot& actor,const Kits& items) {
    for(const auto& k:items) {
        if(k.category==0x1FA32872u || k.category==0x1D4C528Au)return true;
        if(!isGarment(actor.model,k))continue;
        const auto label=pieceName(actor.model,k.id);
        const auto* group=categoryName(k.category);
        const auto text=util::lower(label+" "+(group?group:""));
        for(const auto* name:{"pant","short","undie","swim","bodysuit","legging","skirt","dress","trouser","coverall","jean","brief"})
            if(text.find(name)!=std::string::npos)return true;
    }
    return false;
}

bool stripClothes(const Snapshot& actor,const std::function<bool(const Kit&)>& garment,Kits& removed,std::string& why) {
    removed.clear();
    Kits equipped;
    int clearSamples=0;
    for(int pass=0;pass<14 && isCurrent(actor);++pass) {
        if(!readKits(actor.ped,equipped)) {why="Could not read the current outfit";return false;}
        bool clear=true;
        for(const auto& item:equipped) {
            if(!garment(item))continue;
            clear=false;
            if(std::none_of(removed.begin(),removed.end(),[&](const Kit& old){return old.id==item.id;}))
                removed.push_back(item);
            vh::invoke<void>(0xD91AA37E72B91618ull,actor.ped,item.id);
        }
        clearSamples=clear?clearSamples+1:0;
        if(clearSamples==6)return true;
        WAIT(150);
    }
    if(isCurrent(actor) && readKits(actor.ped,equipped)) {
        Snapshot latest=actor;
        latest.kits=equipped;
        equipped.erase(std::remove_if(equipped.begin(),equipped.end(),garment),equipped.end());
        if(apply(latest,equipped,why,true)) {
            WAIT(800);
            Kits settled;
            if(isCurrent(actor) && readKits(actor.ped,settled) && std::none_of(settled.begin(),settled.end(),garment))return true;
        }
    }
    why=isCurrent(actor)?"The game keeps equipping clothing on this look":"Character changed";
    return false;
}

const std::vector<BodyTexture>& bodyTextures(uint32_t slot) {
    // One representative kit per distinct albedo in the source wardrobe packs.
    static const std::vector<BodyTexture> chest={
        {0xC4A50FF5u,"Lucia","player_story000_00"}, {0xC4F3ABEAu,"Vicki","cs_vicki"},
        {0x768F20FBu,"Tone 3","a_f_m_aa_nudist_nude_mixed_mid_00"},
        {0x42D6759Au,"Tone 4","a_f_m_aa_nudist_nude_mixed_mid_00"},
        {0x1E0360B1u,"Tone 5","a_f_y_aa_nudist_nude_mixed_mid_00"}
    };
    static const std::vector<BodyTexture> groin={
        {0x7D49E472u,"Jason","player_story000_01"},
        {0x0E675C06u,"Tone 2","a_m_m_aa_nudist_nude_mixed_mid_00",0xAE190EBAu},
        {0x1D30F999u,"Tone 3","a_m_m_aa_nudist_nude_mixed_mid_00",0xF5859D96u},
        {0x557EEA34u,"Tone 4","a_m_m_aa_nudist_nude_mixed_mid_00",0x992B7040u}
    };
    return slot==nipples?chest:groin;
}

static bool applyLook(const Snapshot& before, const Kits& target, std::string& why,bool useCompleteOutfit,const Kits& optionalClothes,Ped outfitSource,
                      bool previouslyWorn=false,uint32_t preset=0) {
    why.clear();
    if (!isCurrent(before)) { why = "Active model changed; reopen the wardrobe"; return false; }
    if (target.size() > kMaxKits || std::any_of(target.begin(), target.end(), [](const Kit& k){return k.id == 0;})) {
        why = "Invalid outfit contents"; return false;
    }
    Kits now;
    if (!readKits(before.ped, now) || !same(now, before.kits)) {
        why = "Current outfit changed; select the item again"; return false;
    }
    if (same(now, target)) return true;
    // A one-piece change can be applied as an appearance overlay. Never report
    // it as successful unless every other piece and wear state still matches.
    Collection original, changed;
    const bool cached=previouslyWorn && takePrepared(before,target,changed);
    const bool presetReady=cached || (previouslyWorn && changed.preparePreset(before.model,preset,target));
    if(previouslyWorn)util::log("story skin: restoring %zu pieces (%s)",target.size(),cached?"prepared copy":presetReady?"model preset":"rebuild");
    const bool originalReady=presetReady && original.prepare(before,before.kits);
    AppearanceSource source,physicalPreview;
    std::map<uint64_t,std::unique_ptr<AppearanceSource>> donors;
    const auto needsSource=[&](const Kits& items,uint32_t id){
        return std::any_of(items.begin(),items.end(),[&](const Kit& k){return k.id==id;});
    };
    for (auto slot:{nipples,genitals}) for (const auto& texture:bodyTextures(slot)) {
        if(originalReady)continue;
        if (!(needsSource(target,texture.item)||needsSource(before.kits,texture.item))) continue;
        const auto model=util::modelKey(texture.donor);
        const bool foreignLayer=model!=before.model && model!=game::modelOf(outfitSource);
        if(!donors.count(model) && (texture.outfit || (foreignLayer && (outfitSource.valid() || !vh::invoke<uint32_t>(0xDD880D8F2B9452E2ull,texture.item))))) {
            auto donor=std::make_unique<AppearanceSource>();
            if(donor->open(model,before))donors.emplace(model,std::move(donor));
        }
        auto found=donors.find(model);
        if(found!=donors.end()){
            original.itemSources[texture.item]=found->second->ped;
            changed.itemSources[texture.item]=found->second->ped;
        }
    }
    const auto prepareBodyPreset=[&](Collection& collection,const Kits& kits){
        const auto body=bodyPreset(kits);
        if(!body.outfit)return false;
        collection.resolvedPed=before.ped;
        return collection.preparePreset(body.model,body.outfit,kits);
    };
    bool haveOriginal=originalReady || prepareBodyPreset(original,before.kits) || original.prepare(before,before.kits);
    Snapshot donorLook{outfitSource,game::modelOf(outfitSource),{}};
    bool haveTarget=presetReady || (outfitSource.valid() && changed.prepare(donorLook,target,outfitSource)) ||
        prepareBodyPreset(changed,target) || changed.prepare(before,target);
    auto prepareFromBody=[&](Collection& collection,const Kits& kits) {
        const auto body=bodyPreset(kits);
        if(!body.outfit)return false;
        auto found=donors.find(body.model);
        if(found==donors.end()){
            auto donor=std::make_unique<AppearanceSource>();
            if(!donor->open(body.model,before))return false;
            found=donors.emplace(body.model,std::move(donor)).first;
        }
        // Some NPC head and hair kits have no global inventory entry. The
        // collection native needs the ped owning that kit to resolve it.
        for(const auto& k:kits)
            if(protagonistBodySlot(k.category) || groomingSlot(k.category))collection.itemSources[k.id]=found->second->ped;
        return collection.prepare(before,kits,before.ped) || collection.preparePreset(body.model,body.outfit,kits);
    };
    if(!haveOriginal)haveOriginal=prepareFromBody(original,before.kits);
    if(!haveTarget)haveTarget=prepareFromBody(changed,target);
    if(!haveOriginal && isCurrent(before))haveOriginal=prepareFromGarmentBundle(original,before,before.kits,donors);
    if(!haveTarget && isCurrent(before))haveTarget=prepareFromGarmentBundle(changed,before,target,donors);
    for(const auto& donor:donors){
        if(!haveOriginal)haveOriginal=original.prepare(before,before.kits,donor.second->ped);
        if(!haveTarget)haveTarget=changed.prepare(before,target,donor.second->ped);
    }
    if(!haveOriginal || !haveTarget){
        // A modified appearance may no longer expose the model's original base
        // through the copy native. Obtain those pieces from a fresh instance.
        if(source.open(before.model,before) && isCurrent(before)) {
            if(!haveOriginal)haveOriginal=original.prepare(before,before.kits,source.ped);
            if(!haveTarget)haveTarget=changed.prepare(before,target,source.ped);
        }
        if(!haveOriginal || !haveTarget || !isCurrent(before)){
            if(!isCurrent(before))why="Character changed during outfit preparation";
            else if(!haveOriginal)why="Could not make a complete copy of the current outfit";
            else why="Could not assemble the selected outfit for this model";
            return false;
        }
    }
    const auto previous=sorted(before.kits), next=sorted(target);
    const bool removal=std::includes(previous.begin(),previous.end(),next.begin(),next.end());
    // A fitting dummy has a random outfit of its own. For a garment-only edit
    // on a mixed story body, validate the wear on the actual actor against the
    // complete target and the exact rollback collection prepared above.
    const bool hybrid=before.ped==game::me() && protagonist::activeBody()>=0 && bodyPreset(before.kits).outfit;
    const auto fixedParts=[&](const Kits& items){
        Kits parts;
        for(const auto& k:items)
            if(protagonistBodySlot(k.category) || (!mirrorSlot(k.category) && !isGarment(before.model,k)))parts.push_back(k);
        return parts;
    };
    const bool wardrobeEdit=hybrid && same(fixedParts(before.kits),fixedParts(target));
    bool pending=false;
    if (!previouslyWorn && !removal && !wardrobeEdit && !(before.ped==dressingPed && before.ped!=game::me() && before.ped!=game::basePed())) {
        const auto previewModel=outfitSource.valid()?game::modelOf(before.ped):before.model;
        auto& previewSource=source.ped.valid() && game::modelOf(source.ped)!=previewModel?physicalPreview:source;
        if (!previewSource.ped.valid() && !previewSource.open(previewModel,before)) {
            why="Could not preview this outfit";return false;
        }
        Snapshot preview{previewSource.ped,previewModel,{}};
        previewPed=preview.ped;
        struct ClearPreview { ~ClearPreview(){previewPed={};} } scope;
        // For a full model change, validate the prospective appearance directly on
        // the clean protagonist skeleton. Its random starting outfit can suppress
        // cosmetic layers of the previous skin. The exact rollback collection for
        // the live actor was already prepared above.
        if (!hybrid && !outfitSource.valid() && (!original.wear(preview,pending) || !observe(preview,before.kits,{},true))) {
            why="Could not verify the current look on the preview model";return false;
        }
        if (!changed.wear(preview,pending) || !observe(preview,target,optionalClothes,true)) {
            why="Incompatible with this model";return false;
        }
        WAIT(300);
        if (!observe(preview,target,optionalClothes,true)) {
            why="This model did not keep the requested outfit";return false;
        }
    }
    if(!isCurrent(before) || !readKits(before.ped,now) || !same(now,before.kits)){
        why="The outfit changed while loading; try again";return false;
    }
    if(!useCompleteOutfit && removal){
        for(const auto& old:before.kits)if(!std::binary_search(next.begin(),next.end(),old.packed()))
            vh::invoke<void>(0xD91AA37E72B91618ull,before.ped,old.id);
        if(observe(before,target))return true;
    }
    if(changed.wear(before,pending) && observe(before,target,optionalClothes,true)) {
        if(previouslyWorn && prepared.actor==before.ped && prepared.model==before.model)
            rememberPrepared(changed,target);
        return true;
    }
    if(pending){why="The game is still loading this outfit";return false;}
    if(!isCurrent(before)){why="Character changed during outfit update";return false;}
    if(readKits(before.ped,now) && same(now,before.kits)){why="This model did not accept the requested pieces";return false;}
    if(privateWardrobePed.valid() && before.ped==privateWardrobePed && readKits(before.ped,now)) {
        std::string d;
        const auto actual=sorted(now);
        for(auto& k:target)if(!std::binary_search(actual.begin(),actual.end(),k.packed()))d+=util::fmt(" missing=%08X:%08X:%08X",k.id,k.state,k.category);
        for(auto& k:now)if(!std::binary_search(next.begin(),next.end(),k.packed()))d+=util::fmt(" extra=%08X:%08X:%08X",k.id,k.state,k.category);
        util::log("wardrobe test: renderer difference%s",d.c_str());
    }
    bool restored=original.wear(before,pending) && observe(before,before.kits);
    if(!restored && !pending && isCurrent(before) && (source.ped.valid() || source.open(before.model,before))) {
        Collection recovery;
        restored=recovery.prepare(before,before.kits,source.ped) && recovery.wear(before,pending) && observe(before,before.kits);
    }
    why = restored ? "Model rejected the outfit; previous outfit restored"
                   : "Outfit and restoration could not be verified";
    return false;
}

bool apply(const Snapshot& before,const Kits& target,std::string& why,bool complete,const Kits& optional) {
    if(!applyLook(before,target,why,complete,optional,{}))return false;
    storySkin::wardrobeChanged(before.ped);
    return true;
}

bool restoreStoryOutfit(const Snapshot& before,const Kits& lastWorn,uint32_t preset,std::string& why) {
    // This exact outfit was already accepted on this actor. Keep rollback and
    // render verification, but avoid spawning and dressing another preview ped.
    return applyLook(before,lastWorn,why,true,{},{},true,preset);
}

bool transferLook(Ped actor,Ped source,const Kits& kits,std::string& why) {
    if(dressingPed.valid() || !game::exists(actor) || !game::exists(source) || kits.empty())return false;
    dressingPed=actor;
    struct Release { ~Release(){dressingPed={};} } release;
    Snapshot before;
    return readActor(actor,before,why) && applyLook(before,kits,why,true,{},source);
}

namespace {
// IncludedKits in the two authored BodyShapePreset variations, in application order.
// Each pair identifies a shape control kit and its wardrobe category.
struct ShapeControl { uint32_t item, slot; };
const std::vector<ShapeControl> vickyShape = { // 3A782597
    {0x535C3858,0x6A110F78}, {0x4A8DF156,0x06ACE83B}, {0x3845E72B,0xAF401FA6},
    {0x55BC168D,0x6DD0C267}, {0x01F83D44,0x767601EE}, {0x9187134F,0xE740422F},
    {0x9C73231C,0xE52A2D00}, {0xC16B785B,0xE6DDD8D7}, {0x0A4780C5,0x1F4B44FB}
};
const std::vector<ShapeControl> mandyShape = { // D915AECE
    {0xE50B1137,0x6DD0C267}, {0xE2CF81E3,0xB9CB66E9}, {0x78DBDD55,0x5CD3731A},
    {0x1959E557,0x767601EE}, {0xA58D2940,0xE52A2D00}, {0xE98904DF,0x1BF7ABF8},
    {0x75D96B01,0x0FB7213C}, {0xCA9A0CEF,0x90DCC65A}, {0xBA26C63B,0x3D021A99},
    {0xE180D739,0x127BFC6A}, {0x03FF7512,0xE740422F}, {0x53F9A174,0x7BEA1930}
};
}

bool regionalShapeSlot(uint32_t slot) {
    if(slot==0x2F4A4518u)return true; // Lucia's alternative story shape, group DC01F3A7
    for(const auto* shape:{&vickyShape,&mandyShape})
        for(const auto& part:*shape)if(part.slot==slot)return true;
    return false;
}

bool groomingSlot(uint32_t slot) {
    return slot==0x864B03AEu || slot==0x83BC550Au || slot==0x7C50AD43u || slot==0x83A664E7u;
}

bool mirrorSlot(uint32_t slot) {
    // The story makeup presets expand to four separate layers on the face.
    return groomingSlot(slot) || slot==0xD45CC3CEu || slot==0xA9B16C2Eu ||
        slot==0x637BC818u || slot==0x0242A48Fu;
}

bool protagonistBodySlot(uint32_t slot) {
    switch(slot) {
        case 0x378AD10C: case 0xEA24B45E: case 0xF87BA513: case 0x96EDAE5C: // face, eyes and teeth
        case 0x3817131D: case 0x44925BFD: case 0x1E047664: case 0x2B7F9BC8: // body, shape and skin tone
            return true;
        default: return regionalShapeSlot(slot);
    }
}

bool fitProtagonistBody(const Snapshot& before,uint64_t donorModel,uint32_t preset,Kits& body,
                        const std::function<bool()>& current,std::string& why,uint64_t fitnessShape) {
    AppearanceSource source;
    if(!current())return false;
    if(body.empty()) {
        if(!source.open(donorModel,before)){why="Waiting for body assets";return false;}
        Kits outfit;
        if(!modelOutfit(donorModel,preset,outfit)){why="Body preset unavailable";return false;}
        const auto& shape=donorModel==0x63073D1EE4A0783Aull?vickyShape:mandyShape;
        for(const auto& part:outfit)
            if(protagonistBodySlot(part.category) && !regionalShapeSlot(part.category))body.push_back(part);
        for(const auto& control:shape) {
            auto item=std::find_if(outfit.begin(),outfit.end(),[&](const Kit& k){return k.id==control.item;});
            if(item==outfit.end() || (item->category && item->category!=control.slot)){
                body.clear();why="Could not resolve the original body shape";return false;
            }
            body.push_back({item->id,item->state,control.slot,item->flags});
        }
    }
    if(fitnessShape)replaceCategory(body,{uint32_t(fitnessShape),uint32_t(fitnessShape>>32),0x1E047664u,0});
    for(auto required:{0x378AD10Cu,0xEA24B45Eu,0x3817131Du,0x44925BFDu}){
        if(std::none_of(body.begin(),body.end(),[&](const Kit& k){return k.category==required;})){
            body.clear();why="Body assets have not finished loading";return false;
        }
    }
    auto latest=[&](Kits& out){return current() && isCurrent(before) && readKits(before.ped,out);};
    Kits worn;
    if(!latest(worn) || !same(worn,before.kits)){why="Wardrobe is changing";return false;}
    Kits target;
    for(auto& k:worn)if(!protagonistBodySlot(k.category))target.push_back(k);
    target.insert(target.end(),body.begin(),body.end());
    if(same(target,worn))return true;
    Collection changed,original;
    // On a clothing preview the donor is already streamed. Rebuild directly
    // from its named preset and the clothes on the live actor. No preview ped
    // is needed if the game can resolve both collections from those sources.
    bool haveOriginal=original.prepare(before,worn,before.ped);
    changed.resolvedPed=before.ped;
    if(before.ped==previewPed)for(const auto& part:body)changed.itemSources[part.id]=game::me();
    if(source.ped.valid())for(const auto& part:body)changed.itemSources[part.id]=source.ped;
    // Keep the mirror's live collection (including tint and material settings)
    // as the starting point. Only import the face and body kits from the donor.
    bool haveTarget=changed.copyWorn(before.ped,target);
    AppearanceSource previous;
    // The story actor resolves Lucia's kit catalogue. References for streamed NPC
    // face and hair pieces must come from the character that authored them.
    const auto previousBody=bodyPreset(worn);
    const auto previousModel=previousBody.model;
    const auto previousPreset=previousBody.outfit;
    if(!haveOriginal && previousPreset) {
        Ped prior=source.ped;
        if(previousModel!=donorModel || !prior.valid()){
            if(!previous.open(previousModel,before)){why="Waiting for previous body assets";return false;}
            prior=previous.ped;
        }
        for(const auto& k:worn)if(protagonistBodySlot(k.category) || groomingSlot(k.category)){
            original.itemSources[k.id]=prior;
            if(groomingSlot(k.category))changed.itemSources[k.id]=prior;
        }
    }
    if(!haveOriginal)haveOriginal=original.prepare(before,worn) || (previousPreset && original.preparePreset(previousModel,previousPreset,worn));
    if(!haveTarget) {
        const Ped owner=before.ped==previewPed && preset?game::me():source.ped;
        if(!owner.valid() && !source.open(donorModel,before)){why="Waiting for body assets";return false;}
        for(const auto& k:body)changed.itemSources[k.id]=owner.valid()?owner:source.ped;
        haveTarget=changed.prepare(before,target,before.ped) || (preset && changed.preparePreset(donorModel,preset,target));
    }
    if(!haveOriginal || !haveTarget) {
        why="The game could not combine this body with the current clothes";return false;
    }
    bool pending=false;
    bool ok=vspawn::wearCollection(before.ped,changed.id(),pending,[&]{
        Kits check;return latest(check) && same(check,worn);
    });
    if(pending)changed.release();
    if(ok && observe(before,target,{},true))return true;
    Kits after;
    if(!pending && latest(after) && !same(after,worn)) {
        auto clothes=[](Kits items){
            items.erase(std::remove_if(items.begin(),items.end(),[](const Kit& k){return protagonistBodySlot(k.category);}),items.end());
            return items;
        };
        if(same(clothes(after),clothes(worn))){
            bool restoring=false;
            vspawn::wearCollection(before.ped,original.id(),restoring,[&]{
                Kits check;return latest(check) && same(check,after);
            });
            if(restoring)original.release();
        }
    }
    if(!pending && latest(after) && !same(after,worn) && !same(after,target))why="Wardrobe is changing";
    else why=pending?"Waiting for the game to finish streaming":"Wardrobe rejected the body";
    return false;
}

bool fitWardrobePreview(Ped ped,uint64_t model,uint32_t preset,Kits body,
                        const std::function<bool()>& current,std::string& why) {
    if(previewPed.valid() || ped==game::me() || body.empty() || !current())return false;
    previewPed=ped;
    struct Release { ~Release(){previewPed={};} } release;
    Snapshot before;
    return readActor(ped,before,why) && fitProtagonistBody(before,model,preset,body,current,why);
}

Kit unpack(uint64_t packed) {
    const auto id = uint32_t(packed);
    return {id, uint32_t(packed >> 32), id ? vh::invoke<uint32_t>(0xDD880D8F2B9452E2ull, id) : 0u, 0};
}

void replaceCategory(Kits& items, const Kit& piece) {
    if (!piece.id) return;
    items.erase(std::remove_if(items.begin(), items.end(), [&](const Kit& k) {
        return k.id == piece.id || (piece.category && k.category == piece.category);
    }), items.end());
    items.push_back(piece);
}

void registerClothingCategory(uint32_t category, const char* label) {
    if (!category || category == 0x1E047664u || !label || !*label) return;
    garmentCategories.emplace(category, label);
}

bool clothingCategory(uint32_t category) {
    return garmentCategories.count(category) != 0;
}

const char* categoryName(uint32_t category) {
    auto it = garmentCategories.find(category);
    return it == garmentCategories.end() ? nullptr : it->second.c_str();
}
Kit bodyPart(const Snapshot& s,uint32_t slot){
    constexpr uint32_t base=0x44e21c90u;
    for(const auto& k:s.kits)if(k.category==slot && k.id){
        auto visible=k;visible.state=base;return visible;
    }
    // Vicki accepts Jason's base genital piece as an optional extra layer.
    uint32_t id=0;
    if(slot==0x560bfb65u && s.model==0x63073d1ee4a0783aull)id=0xc4f3abeau;
    if(slot==0x2a7a13a4u){
        if(s.model==0xfbf1dae41545b75dull || s.model==0x63073d1ee4a0783aull)id=0x7d49e472u;
    }
    if(!id){
        auto body=missingBodyParts(s,{},{});
        for(auto& k:body)if(k.category==slot){k.state=base;return k;}
    }
    auto k=unpack((uint64_t(base)<<32)|id);
    // Streamed model-specific pieces can temporarily have no global category.
    // The target ped's rendered slot was verified for these exact model/item pairs.
    if(id && !k.category)k.category=slot;
    return k.id && k.category==slot?k:Kit{};
}

// Exercise normal wardrobe transactions on a newly spawned ped of the requested
// model. No handles supplied by callers can be edited through this test route.
void auditModel(uint64_t model,uint32_t outfit,bool allLooks){
    Ped actor;
    std::string why;
    const Ped player=game::me();
    if(!game::exists(player) || privateWardrobePed.valid() || !model)return;
    if(!game::createPed(model,game::offset(player,4,4,0),game::heading(player),&actor)
        || !actor.valid() || actor==game::me())return util::log("wardrobe test: failed to create private ped");
    privateWardrobePed=actor;
    struct Cleanup {
        ~Cleanup(){
            if(privateWardrobePed.valid() && privateWardrobePed!=game::me() && game::exists(privateWardrobePed))
                game::deleteEntity(privateWardrobePed);
            util::log("wardrobe test: private ped removed=%d",!game::exists(privateWardrobePed));
            privateWardrobePed={};
        }
    } cleanup;
    ENTITY::FREEZE_ENTITY_POSITION(actor,TRUE);
    Snapshot s;
    for(int i=0;i<60;++i){if(readActor(actor,s,why) && !s.kits.empty()) break;WAIT(0);}
    if(s.kits.empty())return util::log("wardrobe test: no rendered kits");
    Snapshot starting=s;
    if(outfit==0xfffffffau){
        AppearanceSource donor;
        if(!donor.open(0x63073D1EE4A0783Aull,s))return;
        Kits wanted;
        if(!captureModelOutfit(donor.ped,wanted))return;
        Collection fromDonor;
        Snapshot donorLook{donor.ped,game::modelOf(donor.ped),wanted};
        const bool prepared=fromDonor.prepare(donorLook,wanted,donor.ped);
        bool pending=false;
        bool applied=prepared && fromDonor.wear(s,pending);
        WAIT(800);
        Kits got;
        captureModelOutfit(actor,got);
        util::log("skin preview: base=%016llX prepared=%d applied=%d exact=%d source=%zu got=%zu",model,prepared,applied,same(got,wanted),wanted.size(),got.size());
        return;
    }
    if(outfit==0xfffffffbu){wardrobe::testCompatibility(starting);return;}
    if(outfit==0xfffffffcu){savedModels::test(starting);return;}
    if(outfit==0xfffffffdu){wardrobe::testLayers(starting);return;}
    auto change=[&](const Kits& desired,const char* label){
        bool ok=apply(s,desired,why);
        std::string outcome=why;
        if(!readActor(actor,s,why))return false;
        if(!ok)util::log("wardrobe test: %s reason=%s desired=%zu observed=%zu",label,outcome.c_str(),desired.size(),s.kits.size());
        ok=ok && same(desired,s.kits);
        util::log("wardrobe test: %s %s count=%zu",label,ok?"pass":"FAIL",s.kits.size());
        return ok;
    };
    if(outfit==0xfffffffeu){
        const auto initial=s.kits;
        Kits removed;
        const bool clean=stripClothes(s,[&](const Kit& k){return isGarment(model,k);},removed,why);
        if(!readActor(actor,s,why))return;
        util::log("body test: one strip stable=%d removed=%zu remaining=%zu",clean,removed.size(),s.kits.size());
        for(auto slot:{nipples,genitals}) {
            auto k=bodyPart(s,slot);
            if(!k.id || k.category!=slot){util::log("body test: no source for %08X",slot);continue;}
            auto setState=[&](uint32_t state,const char* name){
                auto desired=s.kits;
                auto part=k;part.state=state;
                replaceCategory(desired,part);
                const auto old=vh::invoke<uint32_t>(0x8822848B713C385Eull,actor,k.id);
                bool applied=change(desired,name);
                WAIT(700);
                if(!readActor(actor,s,why))return false;
                const auto now=vh::invoke<uint32_t>(0x8822848B713C385Eull,actor,k.id);
                bool verified=applied && now==state && same(desired,s.kits);
                util::log("body test: %s kit=%08X before=%08X after=%08X verified=%d",name,k.id,old,now,verified);
                return verified;
            };
            if(setState(baseState,slot==genitals?"show genitals":"show nipples") && slot==genitals &&
                setState(genitalHidden,"hide genitals"))setState(baseState,"show genitals again");
        }
        change(initial,"restored pre-test appearance");
        return;
    }
    if(outfit){
        Kits selected;
        if(modelOutfit(model,outfit,selected))change(selected,"selected authored outfit");
    }
    Kits clean=missingBodyParts(s,s.kits,{});
    if(!same(clean,s.kits))change(clean,"repair spawn body");
    const auto intact=s.kits;
    Kits stripped=intact;
    stripped.erase(std::remove_if(stripped.begin(),stripped.end(),[model](const Kit& k){return isGarment(model,k);}),stripped.end());
    change(stripped,"strip");
    auto complete=missingBodyParts(s,intact,{});
    change(complete,"restore body after strip");
    const auto equipped=s.kits;
    Kits damaged=equipped;
    const auto drop=std::find_if(damaged.begin(),damaged.end(),[](const Kit& k){return k.category==0x2a7a13a4;});
    if(drop!=damaged.end()) {
        auto body=*drop;
        damaged.erase(drop);
        if(change(damaged,"remove one body layer")){
            auto recovered=missingBodyParts(s,{},{}); // No history, like reopening the menu.
            change(recovered,"restore missing body from model");
            util::log("wardrobe test: layer=%08X recovered=%d all other items exact=%d",body.id,
                std::any_of(s.kits.begin(),s.kits.end(),[&](const Kit& k){return k.packed()==body.packed();}),same(s.kits,equipped));
        }
    }
    if(allLooks){
        std::vector<uint32_t> ids;modelOutfits(model,ids);
        size_t pass=0,attempt=0;
        for(auto id:ids)for(size_t v=0;v<modelOutfitVariants(model,id);++v){
            Kits target;
            if(modelOutfit(model,id,target,v) && !partialOutfit(model,id,v)){
                ++attempt;if(change(target,"model look"))++pass;
            }
        }
        util::log("wardrobe test: outfit coverage %zu/%zu model=%016llX",pass,attempt,model);
    }
    change(starting.kits,"restore original outfit");
}

}
