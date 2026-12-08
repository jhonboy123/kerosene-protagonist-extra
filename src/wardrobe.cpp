// Kerosene - wardrobe: the story characters' clothing, hair and cosmetics through the game's own inventory.
//
// GTA VI keeps Jason's and Lucia's clothes as inventory items (the same item database the shops sell from):
//   root ─ character (item 0x4F31C2D3, one per story character) ─ wardrobe (0x350BCC77 in slot 0x3DABBFA7)
//        ─ every clothing / cosmetic item the character owns, in its category slot, flag byte +0x28 = worn.
// Reading that tree tells exactly what the character has on; _INVENTORY_EQUIP_ITEM_WITH_GUID puts an owned item
// on, and VI_GIVE_ITEM_TO_PED_ASYNC adds one the character doesn't own yet.
#include "kerosene.h"
#include "wardrobe_look.h"
#include "wardrobe_presets.h"
#include <iterator>
#include <map>
#include <set>

namespace wardrobe {
namespace {
struct CatCategory { const char* name; int group; };  // group 0 clothing, 1 hair & body
struct CatItem { uint32_t id; uint16_t cat; uint16_t name, variant; uint8_t gender; };  // gender 0 any, 1 male, 2 female
#include "wardrobe_catalog.inc"
}  // namespace

}  // namespace wardrobe

namespace wardrobe {
namespace {
constexpr uint64_t kGetInventoryId = 0x5C09919CEC2DCB5Dull;  // (Ped) -> int
constexpr uint64_t kGuidFromItem = 0xE7A37576779202C1ull;    // (inv, parent*, item, slot, out*) -> BOOL
constexpr uint64_t kGetItem = 0x3B546F7668FF1710ull;         // (inv, guid*, out*) -> BOOL
constexpr uint64_t kGetChild = 0xD4C7C4BB3265B7A0ull;        // (inv, guid*, index, out*) -> BOOL
constexpr uint64_t kEquip = 0x7AD89F2F8CBCEE1Dull;           // (inv, guid*, BOOL on, Hash reason) -> int
constexpr uint32_t kCharacterItem = 0x4F31C2D3u, kWardrobeItem = 0x350BCC77u, kWardrobeSlot = 0x3DABBFA7u;
constexpr uint32_t kMale = 0x28B9713Fu, kFemale = 0xF31883A7u;  // the body item every wardrobe holds

// INVENTORY_GET_INVENTORY_ITEM's record: +0x00 GUID, +0x10 item, +0x14 parent GUID, +0x24 slot, +0x28 worn,
// +0x30 quantity, +0x38 child count.
struct Rec {
    alignas(16) uint8_t b[128] = {};
    const uint64_t* guid() const { return reinterpret_cast<const uint64_t*>(b); }
    uint32_t u32(int o) const { uint32_t v; memcpy(&v, b + o, 4); return v; }
    uint32_t item() const { return u32(0x10); }
    uint32_t slot() const { return u32(0x24); }
    bool worn() const { return b[0x28] != 0; }
    uint32_t kids() const { return u32(0x38); }
    bool hasParent() const { return u32(0x14) | u32(0x18) | u32(0x1C) | u32(0x20); }
};

bool get(int inv, const uint64_t* guid, Rec* r) {
    *r = Rec{};
    return vh::invoke<BOOL>(kGetItem, inv, guid, r->b, FALSE) != FALSE;
}
bool child(int inv, const uint64_t* guid, int i, Rec* r) {
    *r = Rec{};
    return vh::invoke<BOOL>(kGetChild, inv, guid, i, r->b) != FALSE;
}
uint32_t characterOf(Ped ped) {
    if (!game::exists(ped)) return 0;
    if (ped == game::me()) {
        const int index = vh::invoke<int>(0x26A8372BB81C7A4Full);
        return vh::invoke<uint32_t>(0x6BB683FC651CCE47ull, index);
    }
    const Entity character = vh::invoke<Entity>(0xC2AFEF69CD5E1C47ull, ped);
    return character.valid() ? vh::invoke<uint32_t>(0xE14D40F7F7B2B95Dull, character) : 0;
}
}  // namespace

int inventoryOf(const Ped& p) { return game::exists(p) ? vh::invoke<int>(kGetInventoryId, p) : -1; }

bool load(const Ped& p, Contents* out, std::string* why, int want) {
    *out = Contents{};
    const int inv = inventoryOf(p);
    out->inv = inv;
    if (inv == -1) {
        if (why) *why = "this ped has no wardrobe (only the story characters do)";
        return false;
    }
    // Any wardrobe, then up to the root.
    alignas(16) uint64_t zero[4] = {}, g[4] = {};
    if (!vh::invoke<BOOL>(kGuidFromItem, inv, zero, kWardrobeItem, kWardrobeSlot, g)) {
        if (why) *why = "no wardrobe in this character's inventory";
        return false;
    }
    Rec r;
    for (int up = 0; up < 8 && get(inv, g, &r) && r.hasParent(); ++up) memcpy(g, r.b + 0x14, 16);
    // Which story character: asked for (1 Jason, 0 Lucia), else the ped's own persistent character.
    int male = want;
    if (male < 0) {
        const uint32_t ch = characterOf(p);
        male = ch == 0xD058819Fu ? 0 : 1;  // Lucia, else Jason
    }
    // Each character under the root: pick the one whose body item matches the ped.
    Rec root;
    if (!get(inv, g, &root)) {
        if (why) *why = "inventory root unreadable";
        return false;
    }
    std::vector<Contents> found;
    for (uint32_t i = 0; i < root.kids() && i < 64; ++i) {
        Rec c;
        if (!child(inv, g, int(i), &c) || c.item() != kCharacterItem) continue;
        for (uint32_t j = 0; j < c.kids() && j < 256; ++j) {
            Rec w;
            if (!child(inv, c.guid(), int(j), &w) || w.item() != kWardrobeItem) continue;
            Contents k;
            k.inv = inv;
            k.characterSlot = c.slot();
            memcpy(k.wardrobe, w.b, 16);
            for (uint32_t n = 0; n < w.kids() && n < 8192; ++n) {
                Rec e;
                if (!child(inv, w.guid(), int(n), &e)) continue;
                if (e.item() == kMale) k.male = 1;
                if (e.item() == kFemale) k.male = 0;
                Owned o;
                o.item = e.item();
                o.slot = e.slot();
                o.worn = e.worn();
                memcpy(o.guid, e.b, 16);
                k.items.push_back(o);
            }
            found.push_back(std::move(k));
        }
    }
    if (found.empty()) {
        if (why) *why = "no character wardrobe found";
        return false;
    }
    size_t best = found.size();
    for (size_t i = 0; i < found.size(); ++i)
        if (found[i].male == male) { best = i; break; }
    if (best == found.size()) {
        if (why) *why = "this character's wardrobe is unavailable";
        return false;
    }
    *out = std::move(found[best]);
    return true;
}

int equip(int inv, const uint64_t guid[2], bool on, uint32_t reason) {
    alignas(16) uint64_t g[4] = {guid[0], guid[1], 0, 0};
    return vh::invoke<int>(kEquip, inv, g, on ? TRUE : FALSE, reason);
}

// ============================================================================================
//  Menu
// ============================================================================================
namespace {
constexpr uint32_t kJason = 0x072B3FF4u, kLucia = 0xD058819Fu;
const int kCatCount = int(sizeof(kCats) / sizeof(kCats[0]));
const int kItemCount = int(sizeof(kItems) / sizeof(kItems[0]));

const CatItem* catalog(uint32_t id) {
    // kItems is sorted by category then name; a linear scan of 6k entries is fast enough for menu building,
    // but lookups happen per owned item, so keep an index.
    static std::vector<std::pair<uint32_t, int>> idx;
    if (idx.empty()) {
        idx.reserve(size_t(kItemCount));
        for (int i = 0; i < kItemCount; ++i) idx.emplace_back(kItems[i].id, i);
        std::sort(idx.begin(), idx.end());
    }
    auto it = std::lower_bound(idx.begin(), idx.end(), std::make_pair(id, -1));
    return it != idx.end() && it->first == id ? &kItems[it->second] : nullptr;
}

std::string label(const CatItem& c) {
    std::string n = kStr[c.name];
    if (n.empty()) n = util::fmt(std::string(kCats[c.cat].name) == "Outfits & Uniforms" ? "Outfit %08X" : "Item %08X", c.id);
    if (c.variant && kStr[c.variant][0]) n += " (" + std::string(kStr[c.variant]) + ")";
    return n;
}

using wardrobeLook::Kit;
using wardrobeLook::Kits;
using wardrobeLook::Snapshot;
using Ids = std::vector<uint32_t>;
struct Actor {
    Ped ped;
    uint64_t model;
    bool current() const { return game::exists(ped) && ped == game::me() && model == storySkin::appearance(ped); }
};
Actor active() {
    const Ped p = game::me();
    return {p, game::exists(p) ? storySkin::appearance(p) : 0};
}
constexpr uint32_t luciaNipples=0xC4A50FF5u, vickiNipples=0xC4F3ABEAu, jasonGenitals=0x7D49E472u;
constexpr uint32_t upperBody=0x3817131Du;
struct ForcedLayer {
    Kit piece;
    Kits natural;
    bool custom=false;
};
struct Remembered {
    Snapshot original;
    std::map<uint32_t, Kit> removed;
    Kit lastVisibleGenitals;
    bool keepGenitalsHidden=false;
    ForcedLayer chest,groin;
    int rejectedChest=-1,rejectedGroin=-1;
    Kits lastRepairAttempt;
};
std::map<std::pair<uint64_t,uint64_t>, Remembered> originals;
Snapshot checkpoint;
bool onlyOwned = false, bothGenders = false;
int category = 0, categoryMenu, bundleMenu, otherBundleMenu, rawMenu, presetMenu, modelMenu, variantMenu, page = 0;
uint32_t selectedOutfit = 0;
uint64_t selectedModel = 0;
uint64_t indexedModel = 0;
Ids bundleIds, otherBundleIds, rawIds, presetIds;
size_t bundleCount = 0;

Remembered& remember(const Snapshot& s) {
    auto& r = originals[{s.ped.a,s.ped.b}];
    if (!r.original.model || r.original.model != s.model) { r = {}; r.original = s; }
    return r;
}
bool isClothing(uint64_t model,const Kit& k) {
    return wardrobeLook::isGarment(model,k);
}
void learnSlots() {
    static bool done = false;
    if (done || getGameVersion() != KEROSENE_GAME_BUILD) return;
    for (const auto& c : kItems) {
        const auto& cat = kCats[c.cat];
        if (cat.group || !strcmp(cat.name, "Other") || !strcmp(cat.name, "Outfits & Uniforms")) continue;
        if (vh::invoke<BOOL>(0xE1E167B6AC1CD34Eull, 0, c.id))
            wardrobeLook::registerClothingCategory(vh::invoke<uint32_t>(0xDD880D8F2B9452E2ull, c.id), cat.name);
    }
    done = true;
}
std::string itemName(uint32_t id) {
    if (const auto* c = catalog(id)) return label(*c);
    auto title=wardrobeLook::pieceName(active().model,id);
    if (!title.empty()) return title;
    return util::fmt("Kit %08X", id);
}
bool capture(Snapshot& s, std::string& why) {
    if (!wardrobeLook::read(s, why)) return false;
    learnSlots();
    remember(s);
    return true;
}
void post(const std::string& name, Actor actor, std::function<void(const Snapshot&)> edit) {
    jobs::post(name.c_str(), [actor,edit] {
        if (!actor.current()) return util::notify("Character changed. Reopen Wardrobe.");
        Snapshot s;
        std::string why;
        if (!capture(s, why)) return util::notify("Wardrobe: %s", why.c_str());
        edit(s);
        ui::refresh();
    });
}
void mergeLayer(Kits& target,ForcedLayer& layer,bool newOutfit) {
    if(!layer.piece.id)return;
    Kits natural;
    for(const auto& item:target)if(item.category==layer.piece.category)natural.push_back(item);
    if(newOutfit || (!natural.empty() && std::none_of(natural.begin(),natural.end(),[&](const Kit& k){return k.id==layer.piece.id;})))
        layer.natural=natural;
    wardrobeLook::replaceCategory(target,layer.piece);
}
bool commit(const Snapshot& s, const Kits& dest, const std::string& name, bool notify = true,
            const Ids& requestedPieces={},bool newOutfit=false) {
    auto& history=remember(s);
    auto chest=history.chest,groin=history.groin;
    Kits target=dest,optional;
    mergeLayer(target,chest,newOutfit);
    mergeLayer(target,groin,newOutfit);
    if(!requestedPieces.empty())for(const auto& item:target) {
        if(std::find(requestedPieces.begin(),requestedPieces.end(),item.id)==requestedPieces.end() && isClothing(s.model,item) &&
           std::any_of(s.kits.begin(),s.kits.end(),[&](const Kit& k){return k.packed()==item.packed();}))
            optional.push_back(item);
    }
    if(newOutfit)for(const auto& item:target) {
        // The engine omits this secondary Jason layer in his boxer outfit.
        // All named garments, body geometry and active overrides still have to match.
        if(s.model==0xFBF1DAE41545B75Dull && item.id==0x55A08B23u && item.category==0x2B7F9BC8u)
            optional.push_back(item);
    }
    std::string why;
    if (!wardrobeLook::apply(s,target,why,false,optional)) {
        util::log("wardrobe: %s failed: %s", name.c_str(), why.c_str());
        if (notify) util::notify("%s: %s", name.c_str(), why.c_str());
        return false;
    }
    history.chest=std::move(chest);history.groin=std::move(groin);
    Snapshot actual;
    if(!wardrobeLook::reread(s,actual,why))return false;
    auto& removed = history.removed;
    for (const auto& old : s.kits)
        if (std::none_of(actual.kits.begin(),actual.kits.end(), [&](const Kit& k){ return k.id == old.id; }))
            removed[old.id] = old;
    if (notify) util::notify("%s", name.c_str());
    return true;
}
bool realStory(const Snapshot& s, int& male) {
    if (game::transformed()) return false;
    const auto character = characterOf(s.ped);
    if (character != kJason && character != kLucia) return false;
    male = character == kJason;
    return s.model == (male ? 0xFBF1DAE41545B75Dull : 0x6B13B6B43F959856ull);
}
std::string saveKey(const Snapshot& s) {
    int male = 0;
    return realStory(s, male) ? (male ? "jason" : "lucia") : util::fmt("model_%016llX", s.model);
}
std::wstring outfitsPath() { return util::dataDir() + L"outfits.ini"; }
void eraseClothing(uint64_t model,Kits& target) {
    target.erase(std::remove_if(target.begin(),target.end(),[model](const Kit& k){return isClothing(model,k);}), target.end());
}
bool kitFor(const Snapshot& s, uint32_t id, Kit& kit) {
    auto& known = remember(s).removed;
    auto saved = known.find(id);
    if (saved != known.end()) { kit = saved->second; return true; }
    for (const auto& k : s.kits) if (k.id == id) { kit = k; return true; }
    if (!vh::invoke<BOOL>(0xE1E167B6AC1CD34Eull, 0, id)) return false;
    Ids states;
    presets::states(id, states);
    const uint32_t usual = 0x44E21C90;
    auto it = std::find(states.begin(),states.end(),usual);
    if (it != states.end()) std::rotate(states.begin(),it,it+1);
    else states.insert(states.begin(), usual);
    for (auto state : states) {
        // Validate on an empty private collection before editing the live look.
        uint32_t h = vh::invoke<uint32_t>(0xF3C87E2F9F2FF6B1ull);
        if ((h & 0xFFFF) == 0xFFFF) return false;
        const uint64_t v = uint64_t(state) << 32 | id;
        bool ok = vh::invoke<bool>(0x702229C7017811F7ull, h, v);
        vh::invoke<void>(0x8D7FC24751107432ull, h);
        if (ok) { kit = wardrobeLook::unpack(v); return true; }
    }
    return false;
}
enum class BundleUse { Piece, GameOutfit, PedPreset };

std::set<uint32_t> clothingSlots(const Snapshot& s) {
    std::set<uint32_t> slots;
    for(const auto& k:s.kits)if(k.category && isClothing(s.model,k))slots.insert(k.category);
    return slots;
}

bool outfitGarment(uint64_t model,const Kit& k,const std::set<uint32_t>& wornSlots) {
    if(wardrobeLook::protagonistBodySlot(k.category) || wardrobeLook::mirrorSlot(k.category) || wardrobeLook::isBody(model,k))return false;
    return isClothing(model,k) || wornSlots.count(k.category);
}

bool bundleTarget(const Snapshot& s, uint32_t id, Kits& target, BundleUse use=BundleUse::Piece,Ids* requested=nullptr,uint64_t author=0) {
    std::vector<uint64_t> packed;
    if(use==BundleUse::PedPreset)presets::resolvePreset(id,s.model,packed);
    else presets::resolve(id,s.model,packed);
    if(packed.empty() && author) {
        Kits definition;
        if(wardrobeLook::modelOutfit(author,id,definition))
            for(const auto& part:definition)packed.push_back(part.packed());
    }
    if(packed.empty())return false;
    Kits replacements;
    std::set<uint32_t> categories;
    for (auto v : packed) {
        auto k = wardrobeLook::unpack(v);
        if (!k.id) return false;
        if(requested)requested->push_back(k.id);
        categories.insert(k.category);
        if (std::none_of(replacements.begin(),replacements.end(),[&](const Kit& p){return p.id == k.id;}))
            replacements.push_back(k);
    }
    target = s.kits;
    const auto* entry=catalog(id);
    if(use==BundleUse::GameOutfit && (!entry || !kCats[entry->cat].group)) {
        const auto wornSlots=clothingSlots(s);
        const auto wearable=[&](const Kit& k){return outfitGarment(s.model,k,wornSlots);};
        if(std::any_of(replacements.begin(),replacements.end(),wearable)) {
            // Build the entire look before the single verified wear. This also
            // works on the first selection after a reload or a native wardrobe edit.
            target.erase(std::remove_if(target.begin(),target.end(),wearable),target.end());
            std::copy_if(replacements.begin(),replacements.end(),std::back_inserter(target),wearable);
            return true;
        }
    }
    // A cosmetic set or an individually equipped shop piece edits its own slots.
    target.erase(std::remove_if(target.begin(),target.end(),[&](const Kit& k){
        return (k.category && categories.count(k.category)) ||
            std::any_of(replacements.begin(),replacements.end(),[&](const Kit& p){ return p.id == k.id; });
    }),target.end());
    target.insert(target.end(),replacements.begin(),replacements.end());
    return true;
}
bool applyBundle(const Snapshot& s,uint32_t id,BundleUse use,bool quiet = false) {
    Kits target;
    Ids requested;
    const auto* entry=catalog(id);
    const bool cosmetics=entry && kCats[entry->cat].group==1;
    bool resolved=bundleTarget(s,id,target,use,&requested);
    wardrobeLook::AppearanceSource source;
    if(!resolved && use==BundleUse::GameOutfit) {
        const auto author=wardrobeLook::findOutfitSource(id,{}).model;
        if(author && source.open(author,s) && wardrobeLook::isCurrent(s)){
            requested.clear();
            resolved=bundleTarget(s,id,target,use,&requested,author);
        }
    }
    bool ok = resolved && protagonist::keepBodyForOutfit(s,target,cosmetics) && commit(s,target,util::fmt("Outfit %08X",id),!quiet,requested);
    util::log("qa wardrobe preset model=%016llX id=%08X result=%s",s.model,id,ok?"verified":"failed");
    if (!ok && target.empty() && !quiet) util::notify("No pieces for this model in outfit %08X",id);
    return ok;
}
bool piece(const Snapshot& s, uint32_t id, bool on) {
    Kits target = s.kits;
    auto where = std::find_if(target.begin(),target.end(),[id](const Kit& k){return k.id==id;});
    if (!on) {
        if (where == target.end()) { util::notify("This piece is already off"); return false; }
        target.erase(where);
        return commit(s,target,"Removed " + itemName(id));
    }
    if (where != target.end()) {util::notify("Already wearing %s",itemName(id).c_str());return true;}
    if (const auto* c = catalog(id); c && !strcmp(kCats[c->cat].name,"Outfits & Uniforms")) {
        if (bundleTarget(s,id,target)) return applyBundle(s,id,BundleUse::GameOutfit);
    }
    Kit k;
    if (!kitFor(s,id,k)) return applyBundle(s,id,BundleUse::Piece);
    wardrobeLook::replaceCategory(target,k);
    return commit(s,target,itemName(id),true,isClothing(s.model,k)?Ids{id}:Ids{});
}
void shopPiece(const Snapshot& s,uint32_t id,bool on) {
    if (!piece(s,id,on)) return;
    int male=0;
    if (!realStory(s,male) || !wardrobeLook::isCurrent(s)) return;
    Contents contents;
    if (!load(s.ped,&contents,nullptr,male)) return;
    auto findItem=[&](){return std::find_if(contents.items.begin(),contents.items.end(),[id](const Owned& item){return item.item==id;});};
    auto it=findItem();
    if (it==contents.items.end() && on) {
        std::string why;
        if(!vspawn::giveItem(s.ped,id,1,&why)) {util::notify("Appearance applied; shop ownership unavailable");return;}
        for(int i=0;i<20 && wardrobeLook::isCurrent(s);++i) {
            if(load(s.ped,&contents,nullptr,male) && (it=findItem())!=contents.items.end()) break;
            WAIT(50);
        }
        // load() replaces the contents, so locate the final record afresh.
        it=findItem();
    }
    if(wardrobeLook::isCurrent(s) && it!=contents.items.end() && it->worn!=on) equip(contents.inv,it->guid,on);
}
const Kit* equippedIn(const Kits& kits,uint32_t slot) {
    auto it=std::find_if(kits.begin(),kits.end(),[slot](const Kit& k){return k.category==slot;});
    return it==kits.end()?nullptr:&*it;
}
bool chooseLayer(const Snapshot& s,uint32_t slot,uint32_t id,bool custom,
                 const char* enabledMessage="Body layer override on") {
    if(!PED::IS_PED_HUMAN(s.ped)){util::notify("This character uses a non-human skeleton");return false;}
    auto& history=remember(s);
    auto& current=slot==wardrobeLook::genitals?history.groin:history.chest;
    auto& rejected=slot==wardrobeLook::genitals?history.rejectedGroin:history.rejectedChest;
    rejected=-1;
    if(!id && !current.piece.id)return true;
    auto next=current;
    const bool enable=id!=0;
    Kits target=s.kits;
    if(enable && !next.piece.id) {
        next.natural.clear();
        for(const auto& k:s.kits)if(k.category==slot)next.natural.push_back(k);
    }
    target.erase(std::remove_if(target.begin(),target.end(),[slot](const Kit& k){return k.category==slot;}),target.end());
    if(enable) {
        next.piece={id,wardrobeLook::baseState,slot,0};
        next.custom=custom;
        target.push_back(next.piece);
    }else{
        target.insert(target.end(),next.natural.begin(),next.natural.end());
        next={};
    }
    std::string why;
    if(!wardrobeLook::apply(s,target,why)) {
        util::notify("Body layer: %s",why.c_str());
        return false;
    }
    current=std::move(next);
    history.lastRepairAttempt.clear();
    if(slot==wardrobeLook::genitals && enable){history.lastVisibleGenitals=current.piece;history.keepGenitalsHidden=false;}
    util::notify("%s",enable?enabledMessage:"Body layer override off");
    return true;
}
bool forcePart(const Snapshot& s,uint32_t id) {
    const auto slot=id==jasonGenitals?wardrobeLook::genitals:wardrobeLook::nipples;
    const auto& layer=slot==wardrobeLook::genitals?remember(s).groin:remember(s).chest;
    return chooseLayer(s,slot,layer.piece.id==id && !layer.custom?0:id,false);
}
void customSelector(ui::Menu& menu,const Snapshot& snap,Actor actor,uint32_t slot) {
    const auto& textures=wardrobeLook::bodyTextures(slot);
    const bool chest=slot==wardrobeLook::nipples;
    auto& history=remember(snap);
    const auto& current=chest?history.chest:history.groin;
    const int rejected=chest?history.rejectedChest:history.rejectedGroin;
    static int chestIndex=0,groinIndex=0;
    int* chosen=chest?&chestIndex:&groinIndex;
    *chosen=0;
    std::vector<std::string> labels{"Off"};
    for (const auto& texture:textures) {
        labels.push_back(texture.label);
        if(current.custom && current.piece.id==texture.item)*chosen=int(labels.size())-1;
    }
    if(rejected>0 && size_t(rejected)<labels.size()){
        *chosen=rejected;
        labels[size_t(rejected)]+=" (unavailable)";
    }
    menu.list(chest?"Force Custom Nipples":"Force Custom Penis",chosen,std::move(labels),
        "Left or right to equip a texture. Off restores the previous piece.",[actor,slot,chosen] {
            const int index=*chosen;
            post("Changing body texture",actor,[slot,index](const Snapshot& s) {
                const auto& items=wardrobeLook::bodyTextures(slot);
                if(index>=0 && size_t(index)<=items.size() && !chooseLayer(s,slot,index?items[size_t(index)-1].item:0,true)){
                    auto& h=remember(s);
                    (slot==wardrobeLook::genitals?h.rejectedGroin:h.rejectedChest)=index;
                }
            });
        });
}
Kit visiblePart(const Snapshot& s,uint32_t slot) {
    const Kit* equipped=equippedIn(s.kits,slot);
    if(slot==wardrobeLook::genitals) {
        if(equipped && equipped->state!=wardrobeLook::genitalHidden)return *equipped;
        const auto& saved=remember(s).lastVisibleGenitals;
        if(saved.id && (!equipped || saved.id==equipped->id))return saved;
    }
    return wardrobeLook::bodyPart(s,slot);
}
void setBodyPart(const Snapshot& s,uint32_t slot,bool hide) {
    const auto* equipped=equippedIn(s.kits,slot);
    if(hide && !equipped)return util::notify("No genital piece equipped");
    Kit desired=visiblePart(s,slot);
    if(!desired.id)return util::notify("This model has no matching %s piece",slot==wardrobeLook::genitals?"genital":"nipple");
    if(hide) {desired=*equipped;desired.state=wardrobeLook::genitalHidden;}
    auto& forced=remember(s).groin;
    if(slot==wardrobeLook::genitals && forced.piece.id) {
        desired.id=forced.piece.id;
        Kits target=s.kits;wardrobeLook::replaceCategory(target,desired);
        std::string why;
        if(!wardrobeLook::apply(s,target,why))return util::notify("%s",why.c_str());
        forced.piece=desired;
        remember(s).keepGenitalsHidden=hide;
        util::notify(hide?"Genitals hidden":"Genitals visible");
        return;
    }
    if(equipped && desired.packed()==equipped->packed())return util::notify("Already equipped in this state");
    Kits target=s.kits;
    wardrobeLook::replaceCategory(target,desired);
    if(commit(s,target,slot==wardrobeLook::nipples?"Nipples equipped":hide?"Genitals hidden":"Genitals visible") && slot==wardrobeLook::genitals) {
        remember(s).lastVisibleGenitals=hide?*equipped:desired;
        remember(s).keepGenitalsHidden=hide;
    }
}
void toggleGenitals(const Snapshot& s) {
    const auto* equipped=equippedIn(s.kits,wardrobeLook::genitals);
    if(!equipped)return util::notify("No genital piece equipped. Use Add Penis if available for this model.");
    setBodyPart(s,wardrobeLook::genitals,equipped->state!=wardrobeLook::genitalHidden);
}
void takeAll(const Snapshot& s) {
    Kits removed;
    std::string why;
    bool ok=wardrobeLook::stripClothes(s,[&](const Kit& k){return isClothing(s.model,k);},removed,why);
    auto& history=remember(s);
    for(const auto& item:removed)history.removed[item.id]=item;
    if(!ok)return util::notify("%s",why.c_str());
    Snapshot after;
    if(!wardrobeLook::reread(s,after,why))return;
    const auto chestSlot=wardrobeLook::nipples;
    if(!history.chest.piece.id && !equippedIn(after.kits,chestSlot) && storySkin::femaleAppearance(s.ped,s.model)) {
        // Resolving a resumed story skin can yield. Check the same actor and slot again
        // before enabling the same override that the menu exposes.
        if(!wardrobeLook::reread(s,after,why))return;
        if(!remember(after).chest.piece.id && !equippedIn(after.kits,chestSlot)) {
            chooseLayer(after,chestSlot,luciaNipples,false,"Force Lucia Nipples enabled");
            return;
        }
    }
    if(s.model==0xFBF1DAE41545B75Dull && !history.keepGenitalsHidden) {
        const auto* genital=equippedIn(after.kits,wardrobeLook::genitals);
        const auto* before=equippedIn(s.kits,wardrobeLook::genitals);
        if(before && before->state!=wardrobeLook::genitalHidden)history.lastVisibleGenitals=*before;
        if(!genital || genital->state==wardrobeLook::genitalHidden) {
            setBodyPart(after,wardrobeLook::genitals,false);
            return;
        }
    }
    util::notify(removed.empty()?"No detachable clothing equipped":"Removed %zu clothing pieces",removed.size());
}
void restoreBody(const Snapshot& s) {
    const auto& history=remember(s);
    Kits removed;
    for(const auto& entry:history.removed)removed.push_back(entry.second);
    auto result=wardrobeLook::missingBodyParts(s,history.original.kits,removed);
    if(auto* genital=equippedIn(result,wardrobeLook::genitals);genital && genital->state==wardrobeLook::genitalHidden) {
        auto visible=*genital;
        visible.state=history.lastVisibleGenitals.id==visible.id?history.lastVisibleGenitals.state:wardrobeLook::baseState;
        wardrobeLook::replaceCategory(result,visible);
    }
    if(wardrobeLook::same(result,s.kits))return util::notify("No missing body parts found for this model");
    if(commit(s,result,"Body parts restored"))remember(s).keepGenitalsHidden=false;
}
void restore(const Snapshot& s) { commit(s,remember(s).original.kits,"Original outfit restored"); }
bool deserialize(const Snapshot& s,const std::string& value,Kits& out) {
    if (value.rfind("v2:",0)==0) return wardrobeLook::decodeOutfit(value,out);
    out = s.kits;
    eraseClothing(s.model,out);
    for (const auto& word : util::split(value, ',')) {
        if (word.empty()) continue;
        if (word.size() > 8 || word.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return false;
        uint64_t bits = strtoull(word.c_str(),nullptr,16);
        if (!uint32_t(bits)) return false;
        Kit k;
        if (!kitFor(s,uint32_t(bits),k)) return false;
        wardrobeLook::replaceCategory(out,k);
    }
    return true;
}
void search(int id) {
    ui::textInput("Search by name or hex ID:", ui::get(id).filter, [id](const std::string& f) {
        ui::get(id).filter = f; page = 0; ui::refresh();
    });
}
void filterRows(ui::Menu& m,int id) {
    m.action("Search", "Find a name or ID.",[id]{search(id);});
    if (!m.filter.empty()) m.action("Clear Search","Show every entry.",[id]{ui::get(id).filter.clear(); page=0; ui::refresh();});
}
void modelVariants(ui::Menu& m,const Actor& actor) {
    for (int direction : {-1,1}) {
        std::string name;
        uint64_t key=0;
        if (!peds::outfitVariant(actor.model,direction,&key,&name)) continue;
        m.action(direction>0?"Next Model Variant":"Previous Model Variant",
            "Switch to the related ped model "+name+".",
            [actor,key,name]{jobs::post("Changing model variant",[actor,key,name]{
                if (!actor.current()) return util::notify("Character changed. Reopen Wardrobe.");
                if (game::setPlayerModel(key)) util::notify("Model variant: %s",name.c_str());
                else util::notify("The game did not accept this model variant");
                ui::refresh();
            });});
    }
}
void paginate(ui::Menu& m,int id,const Ids& ids,const std::function<std::string(uint32_t)>& name,
              const std::function<void(uint32_t)>& choose) {
    filterRows(m,id);
    Ids filtered;
    const auto query = util::lower(m.filter);
    for (auto entry : ids) if (query.empty() || util::lower(name(entry)+" "+util::fmt("%08X",entry)).find(query)!=std::string::npos)
        filtered.push_back(entry);
    constexpr int perPage = 80;
    int last = filtered.empty() ? 0 : (int(filtered.size())-1)/perPage;
    page = std::clamp(page,0,last);
    if (last) m.integer("Page",&page,0,last,1,"%d","Browse pages of 80 entries.",[]{ui::refresh();});
    m.info("Results","Entries matching this search.",[count=filtered.size()]{return util::fmt("%zu",count);});
    for (int i=page*perPage; i < int(filtered.size()) && i<(page+1)*perPage; ++i) {
        auto entry=filtered[i];
        m.action(name(entry),util::fmt("ID %08X",entry),[choose,entry]{choose(entry);});
    }
}
bool indexBundles(const Actor& actor) {
    if (indexedModel == actor.model && indexedModel) return true;
    Ids candidates, local, outfits, others;
    if (!presets::bundles(candidates)) return false;
    presets::modelLooks(actor.model,local);
    candidates.insert(candidates.end(),local.begin(),local.end());
    for (const auto& c:kItems) if (!strcmp(kCats[c.cat].name,"Outfits & Uniforms")) candidates.push_back(c.id);
    std::sort(candidates.begin(),candidates.end());
    candidates.erase(std::unique(candidates.begin(),candidates.end()),candidates.end());
    Snapshot current; std::string why;
    if(!capture(current,why) || current.ped!=actor.ped || current.model!=actor.model)return false;
    const auto wornSlots=clothingSlots(current);
    std::map<uint32_t,bool> knownGarments;
    const auto isWearable=[&](uint64_t raw){
        const auto id=uint32_t(raw);
        auto found=knownGarments.find(id);
        if(found!=knownGarments.end())return found->second;
        return knownGarments[id]=outfitGarment(actor.model,wardrobeLook::unpack(raw),wornSlots);
    };
    std::vector<uint64_t> packed;
    for (size_t i=0;i<candidates.size();++i) {
        if (i%64==0) { WAIT(0); if (!actor.current()) return false; }
        const auto id=candidates[i];
        if(!presets::resolve(id,actor.model,packed) || packed.empty())continue;
        const auto* entry=catalog(id);
        const bool outfit=(!entry || !kCats[entry->cat].group) && std::any_of(packed.begin(),packed.end(),isWearable);
        (outfit?outfits:others).push_back(id);
    }
    indexedModel=actor.model; bundleCount=candidates.size(); bundleIds=std::move(outfits); otherBundleIds=std::move(others);
    return true;
}
void pedPreset(const Snapshot& s,uint32_t id) {
    Kits target;
    Ids requested;
    if (bundleTarget(s,id,target,BundleUse::PedPreset,&requested)) {
        if(protagonist::keepBodyForOutfit(s,target))commit(s,target,util::fmt("Ped preset %08X",id),true,requested);
        return;
    }
    const uint32_t previous=vh::invoke<uint32_t>(0xC876053467457493ull,s.ped);
    if (!vh::invoke<bool>(0x047A20AA90AD25A6ull,s.ped,id)) return util::notify("This ped preset was rejected");
    Snapshot now;
    std::string why;
    for (int i=0;i<32;++i) {
        WAIT(0);
        if (!wardrobeLook::isCurrent(s)) return util::notify("Character changed during the preset update");
        if (wardrobeLook::read(now,why) && !wardrobeLook::same(s.kits,now.kits))
            return util::notify("Ped preset %08X changed the rendered outfit",id);
    }
    if (previous != id) vh::invoke<bool>(0x047A20AA90AD25A6ull,s.ped,previous);
    util::notify("Preset %08X produced no confirmed change on this model",id);
}
bool applyModelLook(const Snapshot& s,uint32_t id,size_t variant,bool quiet=false) {
    Kits target;
    bool ok=wardrobeLook::modelOutfit(s.model,id,target,variant);
    Ids requested;
    if(ok && wardrobeLook::partialOutfit(s.model,id,variant)){
        for(const auto& k:target)requested.push_back(k.id);
        Kits merged=s.kits;
        for(const auto& k:target)wardrobeLook::replaceCategory(merged,k);
        target=std::move(merged);
    }
    if(ok && !protagonist::keepBodyForOutfit(s,target)){if(!quiet)util::notify("Wait for the protagonist body to finish loading");return false;}
    if(ok)ok=commit(s,target,wardrobeLook::outfitName(s.model,id),!quiet,requested,!wardrobeLook::partialOutfit(s.model,id,variant));
    util::log("qa wardrobe authored model=%016llX id=%08X variant=%zu result=%s",s.model,id,variant,ok?"verified":"failed");
    return ok;
}
void logSnapshot(const Snapshot& s) {
    std::string part;
    for (size_t i=0;i<s.kits.size();++i) {
        const auto& k=s.kits[i];
        part+=util::fmt("%s%08X:%08X:%08X:%08X",part.empty()?"":",",k.id,k.state,k.category,k.flags);
        if (i%12==11 || i+1==s.kits.size()) {
            util::log("qa wardrobe model=%016llX ped=%llX:%llX count=%zu kits=%s",s.model,s.ped.a,s.ped.b,s.kits.size(),part.c_str());
            part.clear();
        }
    }
    if (s.kits.empty()) util::log("qa wardrobe model=%016llX ped=%llX:%llX count=0 kits=",s.model,s.ped.a,s.ped.b);
}
void logCatalog(const Snapshot& s) {
    if (!indexBundles({s.ped,s.model})) return util::log("qa wardrobe unable to read the outfit catalog");
    Ids compatible;
    std::merge(bundleIds.begin(),bundleIds.end(),otherBundleIds.begin(),otherBundleIds.end(),std::back_inserter(compatible));
    std::string part;
    for (size_t i=0;i<compatible.size();++i) {
        part+=util::fmt("%s%08X",part.empty()?"":",",compatible[i]);
        if (i%60==59 || i+1==compatible.size()) {
            util::log("qa wardrobe presets model=%016llX total=%zu compatible=%s",s.model,bundleCount,part.c_str());
            part.clear();
        }
    }
    if (compatible.empty()) util::log("qa wardrobe presets model=%016llX total=%zu compatible=",s.model,bundleCount);
    util::log("qa wardrobe presets-end model=%016llX total=%zu compatible=%zu",s.model,bundleCount,compatible.size());
    Ids looks;
    presets::pieces(rawIds); presets::catalog(presetIds); presets::modelLooks(s.model,looks);
    util::log("wardrobe database: %zu piece IDs, %zu ped presets, %zu model looks",rawIds.size(),presetIds.size(),looks.size());
}
}  // namespace

bool isCatalogGarment(uint32_t id) {
    const auto* entry=catalog(id);
    if(!entry)return false;
    const auto& cat=kCats[entry->cat];
    return !cat.group && strcmp(cat.name,"Other") && strcmp(cat.name,"Outfits & Uniforms");
}

void savedLookApplied(const Snapshot& before) {
    auto& h=remember(before);
    h.chest={}; h.groin={}; h.lastRepairAttempt.clear();
    h.keepGenitalsHidden=false;
    h.lastVisibleGenitals={};
}
void testCompatibility(const Snapshot& start) {
    Snapshot s=start;std::string why;
    learnSlots();
    for(auto id:{0x1E259C1Du,0x866E9471u,0x8EFB448Au,0x1037C777u}) {
        const auto previous=s.kits;
        const bool ok=piece(s,id,true);
        WAIT(500);
        if(!wardrobeLook::reread(start,s,why))return;
        util::log("wardrobe hair test: kit=%08X accepted=%d previous=%d parts=%zu/%zu",id,ok,wardrobeLook::same(s.kits,previous),s.kits.size(),previous.size());
    }
    for(const auto slot:{wardrobeLook::nipples,wardrobeLook::genitals}) {
        const auto& items=wardrobeLook::bodyTextures(slot);
        const auto original=s.kits;
        for(const auto& item:items) {
            const bool ok=chooseLayer(s,slot,item.item,true);
            WAIT(300);
            if(!wardrobeLook::reread(start,s,why))return;
            auto* p=equippedIn(s.kits,slot);
            const auto& layer=slot==wardrobeLook::nipples?remember(s).chest:remember(s).groin;
            auto withoutSlot=[slot](Kits kits){kits.erase(std::remove_if(kits.begin(),kits.end(),[slot](const Kit& k){return k.category==slot;}),kits.end());return kits;};
            util::log("wardrobe texture test: %08X ok=%d selected=%d other_parts=%d",item.item,ok,p && p->id==item.item && layer.custom,wardrobeLook::same(withoutSlot(original),withoutSlot(s.kits)));
        }
        chooseLayer(s,slot,0,true);
        if(!wardrobeLook::reread(start,s,why))return;
        util::log("wardrobe texture test: slot=%08X off_restored=%d",slot,wardrobeLook::same(original,s.kits));
    }
    originals.erase({s.ped.a,s.ped.b});
}

void testLayers(const Snapshot& start) {
    Snapshot s=start;std::string why;
    learnSlots();
    auto testForce=[&](uint32_t id){
        const auto* previousSkin=equippedIn(s.kits,upperBody);
        const uint64_t originalSkin=previousSkin?previousSkin->packed():0;
        bool ok=forcePart(s,id);
        WAIT(280);
        if(!wardrobeLook::reread(start,s,why))return;
        const auto* skin=equippedIn(s.kits,upperBody);
        util::log("wardrobe test: toggle %08X ok=%d worn=%d upper=%08X skin_preserved=%d count=%zu",id,ok,int(std::any_of(s.kits.begin(),s.kits.end(),[&](const Kit& k){return k.id==id;})),skin?skin->id:0,originalSkin==(skin?skin->packed():0),s.kits.size());
    };
    testForce(luciaNipples);testForce(vickiNipples);testForce(jasonGenitals);
    auto ids=s.model==0xFBF1DAE41545B75Dull?Ids{0x3DF2B50Du,0xF3C33AF1u,0x9D6273EBu,0xBD4DF054u,0x3F2A326Au}:Ids{0x29AF0541u,0x6487D1EDu};
    for(auto id:ids) {
        bool ok=piece(s,id,true);
        WAIT(1000);
        if(!wardrobeLook::reread(start,s,why))return;
        const auto* chest=equippedIn(s.kits,wardrobeLook::nipples);
        const auto* groin=equippedIn(s.kits,wardrobeLook::genitals);
        util::log("wardrobe test: garment %08X ok=%d worn=%d count=%zu chest=%08X groin=%08X",id,ok,int(std::any_of(s.kits.begin(),s.kits.end(),[&](const Kit& k){return k.id==id;})),s.kits.size(),chest?chest->id:0,groin?groin->id:0);
    }
    if(s.model==0xFBF1DAE41545B75Dull) {
        for(auto id:{0x066805B4u,0x068A31C5u,0x07503915u,0x07D2C128u,0x08D086CDu}){
            bool ok=applyModelLook(s,id,0,true);
            WAIT(2750);
            if(!wardrobeLook::reread(start,s,why))return;
            Kits wanted;wardrobeLook::modelOutfit(s.model,id,wanted,0);
            size_t expected=0,actual=0;
            for(const auto& k:wanted)if(isClothing(s.model,k)) {
                ++expected;
                actual+=std::any_of(s.kits.begin(),s.kits.end(),[&](const Kit& w){return w.id==k.id;});
            }
            auto* chest=equippedIn(s.kits,wardrobeLook::nipples);
            auto* skin=equippedIn(s.kits,upperBody);
            auto* groin=equippedIn(s.kits,wardrobeLook::genitals);
            util::log("wardrobe test: model outfit %08X ok=%d garments=%zu/%zu chest=%08X skin=%08X groin=%08X",id,ok,actual,expected,chest?chest->id:0,skin?skin->id:0,groin?groin->id:0);
        }
    }
    if(remember(s).chest.piece.id)testForce(remember(s).chest.piece.id);
    if(remember(s).groin.piece.id)testForce(jasonGenitals);
    originals.erase({start.ped.a,start.ped.b});
}
void diagnostic(const std::string& command, uint32_t id, uint32_t variant) {
    Snapshot s;
    std::string why;
    if (!capture(s,why)) return util::log("qa wardrobe unavailable: %s",why.c_str());
    static Snapshot routeOriginal;
    if (command=="wdump") logSnapshot(s);
    else if (command=="wpresets") logCatalog(s);
    else if (command=="wpreset") applyBundle(s,id,BundleUse::GameOutfit,true);
    else if (command=="wauthored") {
        Ids ids;
        wardrobeLook::modelOutfits(s.model,ids);
        util::log("qa wardrobe authored model=%016llX count=%zu",s.model,ids.size());
        for(auto outfit:ids) util::log("qa wardrobe authored id=%08X variants=%zu name=%s",outfit,wardrobeLook::modelOutfitVariants(s.model,outfit),wardrobeLook::outfitName(s.model,outfit).c_str());
    }
    else if (command=="wlook") applyModelLook(s,id,variant,true);
    else if (command=="wauditlooks") {
        Ids ids;wardrobeLook::modelOutfits(s.model,ids);
        size_t ordinal=0, attempted=0, pass=0;
        const auto limit=std::min<uint32_t>(variant?variant:12,60);
        for(auto outfit:ids) for(size_t v=0;v<wardrobeLook::modelOutfitVariants(s.model,outfit);++v) {
            if (ordinal++<id || attempted==limit) continue;
            Snapshot cur;
            if (!wardrobeLook::isCurrent(s) || !wardrobeLook::read(cur,why)) return util::log("qa wardrobe audit interrupted: actor changed");
            ++attempted;
            if(applyModelLook(cur,outfit,v,true))++pass;
        }
        Snapshot after;
        bool ok=wardrobeLook::isCurrent(s) && wardrobeLook::read(after,why);
        if(ok) ok=wardrobeLook::apply(after,s.kits,why);
        util::log("qa wardrobe audit model=%016llX start=%u tested=%zu pass=%zu total=%zu restore=%s",s.model,id,attempted,pass,ordinal,ok?"verified":"failed");
    }
    else if (command=="wpieceon" || command=="wpieceoff") piece(s,id,command=="wpieceon");
    else if (command=="wroutecapture") { routeOriginal=s; logSnapshot(s); }
    else if (command=="wrouterestore") {
        bool ok=routeOriginal.model==s.model && commit(s,routeOriginal.kits,"Pre-test outfit restored",false);
        util::log("qa wardrobe route restore model=%016llX result=%s",s.model,ok?"verified":"failed");
    }
    else if (command=="wcheckpoint") {
        checkpoint=s;
        util::log("qa wardrobe checkpoint model=%016llX result=captured",s.model);
    } else if (command=="wrollback") {
        bool ok=wardrobeLook::isCurrent(checkpoint) && commit(s,checkpoint.kits,"Checkpoint restored",false);
        util::log("qa wardrobe rollback model=%016llX result=%s",s.model,ok?"verified":"failed");
    } else if (command=="wrestore") restore(s);
    else if (command=="wbody") restoreBody(s);
    else if (command=="wstrip") takeAll(s);
}
int buildNsfwMenu() {
    const int menu = ui::create("NSFW", "wardrobe");
    ui::get(menu).rebuild = [](ui::Menu& m) {
        Snapshot s;
        std::string why;
        if (!capture(s, why)) {
            m.info("Appearance unavailable", why);
            return;
        }
        Actor actor{s.ped, s.model};
        m.action("Take Off Everything","Remove detachable clothing and accessories. A female model with an empty nipple slot gets Force Lucia Nipples.",[actor]{post("Taking off clothes",actor,takeAll);});
        m.action("Restore Body Parts","Restore missing body components from this model's own look. Keep clothing and physique.",[actor]{post("Restoring body parts",actor,restoreBody);});
        const auto* genital=equippedIn(s.kits,wardrobeLook::genitals);
        const std::string visibility=!genital?"Not equipped":genital->state==wardrobeLook::genitalHidden?"Hidden":"Visible";
        m.action("Genitals","Switch the equipped piece between its hidden and visible states. Clothing can cover it.",[actor]{post("Changing genital visibility",actor,toggleGenitals);}).val([visibility]{return visibility;});
        m.action("Add Nipples","Equip the model's nipple piece when available.",[actor]{post("Adding nipples",actor,[](const Snapshot& s){setBodyPart(s,wardrobeLook::nipples,false);});});
        m.action("Add Penis",actor.model==0x63073D1EE4A0783Aull?"Add Jason's genital piece to Vicki. Clothing can cover it.":"Equip this model's genital piece in its visible state, when available.",[actor]{post("Adding genital piece",actor,[](const Snapshot& s){setBodyPart(s,wardrobeLook::genitals,false);});});
        for(auto id:{luciaNipples,vickiNipples,jasonGenitals}) {
            std::string label=id==luciaNipples?"Force Lucia Nipples":id==vickiNipples?"Force Vicky Nipples":"Force Penis";
            const auto& layer=id==jasonGenitals?remember(s).groin:remember(s).chest;
            bool on=layer.piece.id==id && !layer.custom;
            m.action(label,id==jasonGenitals?"Keep the genital piece through outfit changes. Clothes may cover it. Select again to restore.":"Equip this nipple piece on the character's own skin. Select again to restore the previous piece.",
                     [actor,id,label]{post(label,actor,[id](const Snapshot& s){forcePart(s,id);});}).val([on]{return std::string(on?"On":"Off");});
            if(id==vickiNipples)customSelector(m,s,actor,wardrobeLook::nipples);
            if(id==jasonGenitals)customSelector(m,s,actor,wardrobeLook::genitals);
        }
    };
    return menu;
}

int buildMenu(int nsfwMenu) {
    int menu=ui::create("Wardrobe","wardrobe");
    int wearing=ui::create("Wearing Now","wardrobe_wearing");
    int removed=ui::create("Recently Removed","wardrobe_removed");
    int clothing=ui::create("Clothing","wardrobe_clothing");
    int body=ui::create("Hair & Body","wardrobe_body");
    int slots=ui::create("Saved Outfits","wardrobe_outfits");
    categoryMenu=ui::create("Category","wardrobe_category");
    modelMenu=ui::create("Model Outfits","wardrobe_model_outfits");
    variantMenu=ui::create("Outfit Variants","wardrobe_outfit_variants");
    bundleMenu=ui::create("Game Outfit Bundles","wardrobe_game_outfits");
    otherBundleMenu=ui::create("Other Game Bundles","wardrobe_other_bundles");
    presetMenu=ui::create("Ped Presets","wardrobe_ped_presets");
    rawMenu=ui::create("All Game Kits","wardrobe_kits");
    auto resetPage=[] {page=0;};
    ui::get(menu).rebuild=[=](ui::Menu& m) {
        Snapshot s; std::string why;
        m.info("Current Model","Wardrobe follows the character you control.",[]{return peds::nameOf(active().model);});
        if (!capture(s,why)) {m.info("Appearance unavailable",why);modelVariants(m,active());return;}
        Actor actor{s.ped,s.model};
        m.link("Wearing Now",wearing,"Select a rendered piece to remove it.").val([n=s.kits.size()]{return util::fmt("%zu",n);});
        m.link("NSFW",nsfwMenu,"Nudity and intimate body components.");
        m.link("Recently Removed",removed,"Put a piece back in its previous wear state.");
        m.action("Restore Original Outfit","Restore the full look captured for this actor.",[actor]{post("Restoring outfit",actor,restore);});
        m.link("Model Outfits",modelMenu,"Outfits and variants supplied for this exact character model.",resetPage);
        m.link("Clothing",clothing,"Browse named clothing by category.").link("Hair & Body",body,"Browse cosmetic items.");
        m.link("Outfits",slots,"Save or load exact looks for the current model.");
        m.link("Game Outfit Bundles",bundleMenu,"Replace worn clothing and accessories with the selected outfit.",resetPage);
        m.link("Other Game Bundles",otherBundleMenu,"Cosmetic and component sets without identified clothing for this model.",resetPage);
        m.link("Ped Presets",presetMenu,"Named game preset IDs. Availability depends on the model.",resetPage);
        m.link("All Game Kits",rawMenu,"Search the loaded kit registry, including pieces outside the shops.",resetPage);
        int male=0;
        if (realStory(s,male)) {
            m.toggle("Wardrobe Items Only",&onlyOwned,"In the shop catalog, show only items already owned by this protagonist.");
            util::Ini ini; ini.load(outfitsPath());
            uint32_t saved=uint32_t(strtoul(ini.get(saveKey(s)+"_story").c_str(),nullptr,16));
            if (saved) m.action("Restore Story Outfit","Reapply the previously saved mission outfit for this protagonist.",[actor,saved,male]{
                post("Restoring story outfit",actor,[saved,male](const Snapshot& s){
                    const auto who=male?kJason:kLucia;
                    auto h=vh::invoke<uint32_t>(0x0E21C2761D0FB0EBull,who,saved);
                    bool pending=false;
                    if ((h&0xffff)==0xffff || !vspawn::wearCollection(s.ped,h,pending,[&s]{return wardrobeLook::isCurrent(s);}))
                        return util::notify("This story outfit is unavailable");
                    if (wardrobeLook::isCurrent(s)) vh::invoke<void>(0x12E2F421D207632Dull,who,saved);
                });
            });
        }
        m.toggle("Both Genders",&bothGenders,"Show clothing tagged for either protagonist. Model compatibility varies.");
        modelVariants(m,actor);
    };
    ui::get(modelMenu).rebuild=[](ui::Menu& m){
        const auto actor=active();
        Ids ids;wardrobeLook::modelOutfits(actor.model,ids);
        if(ids.empty()) {m.info("No authored outfits listed","Use Wearing Now to edit detachable layers, or browse Game Outfit Bundles.");return;}
        for (auto id:ids) {
            std::string name=wardrobeLook::outfitName(actor.model,id);
            size_t variants=wardrobeLook::modelOutfitVariants(actor.model,id);
            if(variants>1) m.link(name,variantMenu,"Select the version of this outfit.",[actor,id]{selectedModel=actor.model;selectedOutfit=id;})
                .val([variants]{return util::fmt("%zu versions",variants);});
            else m.action(name,"Wear this model's full outfit.",[actor,id]{post("Wearing outfit",actor,[id](const Snapshot& s){applyModelLook(s,id,0);});});
        }
    };
    ui::get(variantMenu).rebuild=[](ui::Menu& m){
        const auto actor=active();auto id=selectedOutfit;
        if(actor.model!=selectedModel){m.info("Character changed","Reopen Model Outfits.");return;}
        m.title=wardrobeLook::outfitName(actor.model,id);
        const size_t count=wardrobeLook::modelOutfitVariants(actor.model,id);
        for(size_t v=0;v<count;++v) m.action(util::fmt("Version %zu",v+1),"Wear this version.",[actor,id,v]{
            post("Wearing outfit",actor,[id,v](const Snapshot& s){applyModelLook(s,id,v);});});
    };
    ui::get(wearing).rebuild=[](ui::Menu& m) {
        Snapshot s; std::string why;
        if (!capture(s,why)) {m.info("Appearance unavailable",why);return;}
        if(s.kits.empty()) m.info("No detachable kits","This model exposes no worn pieces in its kit list.");
        for (const auto& k:s.kits) {
            auto c=catalog(k.id);
            const char* group=wardrobeLook::categoryName(k.category);
            const auto groupName=c?std::string(kCats[c->cat].name):group?std::string(group):util::fmt("Slot %08X",k.category);
            if (wardrobeLook::isBody(s.model,k) || (!isClothing(s.model,k) && !c)) {
                m.info(itemName(k.id),"An appearance layer supplied by this model.").val([groupName]{return groupName;});
                continue;
            }
            m.action(itemName(k.id),"Take this rendered piece off.",[actor=Actor{s.ped,s.model},id=k.id]{
                post("Removing piece",actor,[id](const Snapshot& s){piece(s,id,false);});
            }).val([groupName]{return groupName;});
        }
    };
    ui::get(removed).rebuild=[](ui::Menu& m){
        Snapshot s; std::string why;
        if (!capture(s,why)){m.info("Appearance unavailable",why);return;}
        const auto& items=remember(s).removed;
        if(items.empty()) m.info("No removed pieces","Items taken off this actor appear here.");
        for (const auto& row:items) {
            auto id=row.first;
            if(std::any_of(s.kits.begin(),s.kits.end(),[id](const Kit& k){return k.id==id;})) continue;
            m.action(itemName(id),"Restore this piece.",[id,actor=Actor{s.ped,s.model}]{post("Putting on piece",actor,[id](const Snapshot& s){piece(s,id,true);});});
        }
    };
    auto categories=[](ui::Menu& m,int group){
        std::set<std::string> seen;
        for(int i=0;i<kCatCount;++i) if(kCats[i].group==group && seen.emplace(kCats[i].name).second)
            m.link(kCats[i].name,categoryMenu,"Browse this category.",[i]{category=i;page=0;ui::get(categoryMenu).filter.clear();});
    };
    ui::get(clothing).rebuild=[categories](ui::Menu& m){categories(m,0);};
    ui::get(body).rebuild=[categories](ui::Menu& m){categories(m,1);};
    ui::get(categoryMenu).rebuild=[](ui::Menu& m){
        Snapshot s; std::string why;
        if (!capture(s,why)){m.info("Appearance unavailable",why);return;}
        m.title=kCats[category].name;
        int male=0; const bool story=realStory(s,male);
        if(!story) male=PED::IS_PED_MALE(s.ped)?1:0;
        std::set<uint32_t> owned, worn;
        if(onlyOwned && story){Contents c;if(load(s.ped,&c,nullptr,male))for(const auto& item:c.items)owned.insert(item.item);}
        for(const auto& k:s.kits)worn.insert(k.id);
        Ids ids;
        for(const auto& c:kItems) if(kCats[c.cat].group==kCats[category].group && !strcmp(kCats[c.cat].name,kCats[category].name) &&
            (bothGenders || !c.gender || c.gender==(male?1:2)) && (!onlyOwned || !story || owned.count(c.id))) ids.push_back(c.id);
        auto display=[worn](uint32_t id){return itemName(id)+(worn.count(id)?" [worn]":"");};
        paginate(m,categoryMenu,ids,display,[actor=Actor{s.ped,s.model}](uint32_t id){post("Changing piece",actor,[id](const Snapshot& current){
            bool on=std::none_of(current.kits.begin(),current.kits.end(),[id](const Kit& k){return k.id==id;});shopPiece(current,id,on);
        });});
    };
    const auto buildBundles=[](ui::Menu& m,int menu,bool outfits){
        Actor actor=active();
        if(indexedModel!=actor.model || !indexedModel){
            m.info("Reading game outfits","Reading this character model's outfit definitions.");
            jobs::post("Indexing game outfits",[actor]{if(actor.current() && indexBundles(actor))ui::refresh();});
            return;
        }
        paginate(m,menu,outfits?bundleIds:otherBundleIds,[outfits](uint32_t id){return catalog(id)?itemName(id):util::fmt(outfits?"Outfit %08X":"Set %08X",id);},
            [actor,outfits](uint32_t id){post(outfits?"Applying game outfit":"Applying component set",actor,[id,outfits](const Snapshot& s){
                applyBundle(s,id,outfits?BundleUse::GameOutfit:BundleUse::Piece);
            });});
    };
    ui::get(bundleMenu).rebuild=[buildBundles](ui::Menu& m){buildBundles(m,bundleMenu,true);};
    ui::get(otherBundleMenu).rebuild=[buildBundles](ui::Menu& m){buildBundles(m,otherBundleMenu,false);};
    ui::get(presetMenu).rebuild=[](ui::Menu& m){
        Actor actor=active(); presets::catalog(presetIds);
        paginate(m,presetMenu,presetIds,[](uint32_t id){return util::fmt("Preset %08X",id);},
            [actor](uint32_t id){post("Applying ped preset",actor,[id](const Snapshot& s){pedPreset(s,id);});});
    };
    ui::get(rawMenu).rebuild=[](ui::Menu& m){
        Actor actor=active(); if(rawIds.empty())presets::pieces(rawIds);
        paginate(m,rawMenu,rawIds,itemName,[actor](uint32_t id){post("Wearing game kit",actor,[id](const Snapshot& s){piece(s,id,true);});});
    };
    ui::get(slots).rebuild=[](ui::Menu& m){
        Snapshot s;std::string why;
        if(!capture(s,why)){m.info("Appearance unavailable",why);return;}
        Actor actor{s.ped,s.model}; auto key=saveKey(s);
        util::Ini ini;ini.load(outfitsPath());
        m.action("Original Outfit","Restore the look this actor wore on first opening Wardrobe.",[actor]{post("Restoring outfit",actor,restore);});
        auto show=[&](const std::string& name,const std::string& value) {
            m.action(name,value.empty()?"Empty slot.":"Put this saved outfit on.",[value,name,actor]{
                if(value.empty())return util::notify("Empty outfit slot");
                post(name,actor,[value,name](const Snapshot& s){Kits dest;if(!deserialize(s,value,dest))return util::notify("This saved outfit could not be resolved");commit(s,dest,name);});
            }).val([value]{return std::string(value.empty()?"Empty":"Saved");});
        };
        auto oldOriginal=ini.get(key+"_original");
        if(!oldOriginal.empty())show("Previously Saved Original",oldOriginal);
        for(int i=1;i<=5;++i){
            auto slotKey=key+"_"+std::to_string(i);
            show("Wear Outfit "+std::to_string(i),ini.get(slotKey));
            m.action("Save Current As Outfit "+std::to_string(i),"Save the full render states for this model.",[actor,slotKey]{
                post("Saving outfit",actor,[slotKey](const Snapshot& s){
                    util::Ini all;all.load(outfitsPath());all.set(slotKey,wardrobeLook::encodeOutfit(s.kits));
                    util::notify(all.save(outfitsPath(),"# Kerosene outfits\n")?"Outfit saved":"Could not save this outfit");
                });
            });
        }
    };
    return menu;
}
void tick(double now) {
    static double next=0;
    if(now<next || jobs::busy())return;
    next=now+1.25;
    const auto actor=active();
    auto it=originals.find({actor.ped.a,actor.ped.b});
    if(it==originals.end() || it->second.original.model!=actor.model)return;
    auto& h=it->second;
    if(!h.chest.piece.id && !h.groin.piece.id)return;
    Snapshot s;std::string why;
    if(!wardrobeLook::read(s,why) || s.kits.empty())return;
    const auto present=[&](const Kit& wanted){
        return !wanted.id || std::any_of(s.kits.begin(),s.kits.end(),[&](const Kit& k){return k.packed()==wanted.packed();});
    };
    const auto* genital=equippedIn(s.kits,wardrobeLook::genitals);
    bool covered=h.groin.piece.id && genital && h.groin.piece.id==genital->id &&
        h.groin.piece.state==wardrobeLook::baseState && genital->state==wardrobeLook::genitalHidden && wardrobeLook::coversGroin(s,s.kits);
    if(present(h.chest.piece) && (present(h.groin.piece) || covered)){h.lastRepairAttempt.clear();return;}
    if(wardrobeLook::same(s.kits,h.lastRepairAttempt))return;
    h.lastRepairAttempt=s.kits;
    jobs::post("Keeping body layers",[actor,s]{
        Snapshot latest;std::string why;
        if(!actor.current() || !wardrobeLook::reread(s,latest,why) || !wardrobeLook::same(s.kits,latest.kits))return;
        auto& current=remember(latest);
        if(current.chest.piece.id || current.groin.piece.id) {
            if(commit(latest,latest.kits,"Keeping body layers",false))ui::refresh();
        }
    });
}
void testTakeAll(){post("Taking off clothes",active(),takeAll);}
void testWear(uint32_t id,bool on){post("Changing piece",active(),[id,on](const Snapshot& s){piece(s,id,on);});}
}  // namespace wardrobe
