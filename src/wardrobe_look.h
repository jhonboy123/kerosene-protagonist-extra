#pragma once
#include "kerosene.h"

namespace wardrobeLook {
struct Kit {
    uint32_t id = 0, state = 0, category = 0, flags = 0;
    uint64_t packed() const { return (uint64_t(state) << 32) | id; }
};
using Kits = std::vector<Kit>;
struct Snapshot {
    Ped ped;
    uint64_t model = 0;
    Kits kits;
};

struct AppearanceSource {
    Ped ped{};
    AppearanceSource()=default;
    AppearanceSource(const AppearanceSource&)=delete;
    AppearanceSource& operator=(const AppearanceSource&)=delete;
    ~AppearanceSource();
    bool open(uint64_t model,const Snapshot& actor);
};

// Reads the active ped's rendered kits. A successful empty result is a real
// empty list; an unavailable render description returns false.
bool read(Snapshot& result, std::string& why);
bool captureModelOutfit(Ped actor, Kits& kits);
bool transferLook(Ped actor, Ped source, const Kits& kits, std::string& why);
bool protagonistBodySlot(uint32_t slot);
bool groomingSlot(uint32_t slot);
bool mirrorSlot(uint32_t slot);
bool regionalShapeSlot(uint32_t slot);
bool fitProtagonistBody(const Snapshot& before,uint64_t donorModel,uint32_t preset,Kits& body,
                        const std::function<bool()>& current,std::string& why,uint64_t fitnessShape=0);
bool fitWardrobePreview(Ped ped,uint64_t model,uint32_t preset,Kits body,
                        const std::function<bool()>& current,std::string& why);
std::string encodeOutfit(const Kits& kits);
bool decodeOutfit(const std::string& encoded, Kits& kits);
bool dressModel(Ped actor, uint64_t model, const Kits& kits, std::string& why);
bool reread(const Snapshot& actor,Snapshot& result,std::string& why);
Kit bodyPart(const Snapshot& actor,uint32_t slot);
constexpr uint32_t genitals = 0x2A7A13A4u, nipples = 0x560BFB65u;
constexpr uint32_t genitalHidden = 0x6E40CCF6u, baseState = 0x44E21C90u;
struct BodyTexture { uint32_t item; const char* label; const char* donor; uint32_t outfit=0; };
const std::vector<BodyTexture>& bodyTextures(uint32_t slot);
bool stripClothes(const Snapshot& actor,const std::function<bool(const Kit&)>& garment,Kits& removed,std::string& why);
void auditModel(uint64_t model,uint32_t outfit,bool allLooks);
bool isCurrent(const Snapshot& snapshot);
bool same(const Kits& left, const Kits& right);
bool coversGroin(const Snapshot& actor,const Kits& items);
// Worker fiber only. Rejects stale snapshots and verifies the actual result.
bool apply(const Snapshot& before, const Kits& target, std::string& why,bool useCompleteOutfit=false,const Kits& optionalClothes={});
bool restoreStoryOutfit(const Snapshot& before,const Kits& lastWorn,uint32_t preset,std::string& why);
void primeStoryOutfit(Ped actor,uint64_t model,uint64_t revision,const Kits& wanted,double now,Ped appearanceSource={});
void clearPreparedStoryOutfit();
Kit unpack(uint64_t packed);
void replaceCategory(Kits& items, const Kit& piece);

// A retail garment's native slot also identifies script-only pieces on that
// same slot. Do not register body/cosmetic records or composite outfit ids.
void registerClothingCategory(uint32_t category, const char* label);
bool clothingCategory(uint32_t category);
const char* categoryName(uint32_t category);
uint32_t coveringOutfit(uint64_t model,const Kits& target);
struct OutfitSource { uint64_t model=0; uint32_t outfit=0; };
OutfitSource findOutfitSource(uint32_t outfit,const std::vector<uint32_t>& pieces);
bool isBody(uint64_t model,const Kit& piece);
bool isGarment(uint64_t model,const Kit& piece);
bool partialOutfit(uint64_t model,uint32_t id,size_t index);
bool modelOutfits(uint64_t model,std::vector<uint32_t>& ids);
size_t modelOutfitVariants(uint64_t model,uint32_t outfit);
bool modelOutfit(uint64_t model,uint32_t outfit,Kits& out,size_t variant=0);
std::string pieceName(uint64_t model,uint32_t id);
std::string outfitName(uint64_t model,uint32_t outfit);
Kits missingBodyParts(const Snapshot& current,const Kits& original,const Kits& removed);
}
namespace protagonist {
bool keepBodyForOutfit(const wardrobeLook::Snapshot& actor,wardrobeLook::Kits& pieces,bool cosmetics=false);
}
namespace wardrobe {
bool isCatalogGarment(uint32_t id);
void testLayers(const wardrobeLook::Snapshot& start);
void testCompatibility(const wardrobeLook::Snapshot& start);
void savedLookApplied(const wardrobeLook::Snapshot& before);
}
namespace savedModels {
struct Entry {
    uint64_t model = 0;
    std::string outfit, name;
};
bool find(const std::string& key, Entry& entry);
std::vector<std::pair<std::string,Entry>> entries();
void loadKey(const std::string& key);
void addToMenu(int pedsMenu);
void test(const wardrobeLook::Snapshot& actor);
}
namespace storySkin {
bool chooseOutfit(uint32_t owner,Ped actor,uint64_t model,const wardrobeLook::Kits& kits);
bool previousLucia(Ped actor,uint64_t& model,wardrobeLook::Kits& kits,bool& customized);
bool restoreLucia(Ped actor,uint64_t model,const wardrobeLook::Kits& kits,bool customized);
}
