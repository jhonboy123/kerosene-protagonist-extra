#include "wardrobe_look.h"
#include <fstream>
#include <map>
#include <set>

namespace wardrobeLook {
namespace {
struct PieceInfo { char kind; std::string name; };
struct Outfit { std::string name; std::vector<std::vector<uint64_t>> variants; std::vector<bool> partial; };
struct Model {
    std::map<uint32_t,PieceInfo> pieces;
    std::map<uint32_t,Outfit> outfits;
};
// Keep only the selected model parsed. Ambient models can have over a hundred looks.
class ModelFile {
    std::wstring path;
    std::map<uint64_t,std::streamoff> offsets;
public:
    explicit ModelFile(const wchar_t* name) : path(util::dataDir()+name) {
        std::ifstream in(path,std::ios::binary);
        std::string line;
        if(!std::getline(in,line) || line!="wardrobe-models-v1")return;
        while(std::getline(in,line)) if(line.rfind("M\t",0)==0)
            offsets[util::modelKey(line.substr(2))]=in.tellg();
        util::log("wardrobe: indexed %zu models", offsets.size());
    }
    void read(uint64_t key, Model& model, bool expanded) const {
        auto pos=offsets.find(key);
        if(pos==offsets.end())return;
        std::ifstream in(path,std::ios::binary);
        in.seekg(pos->second);
        std::string line;
        while(std::getline(in,line) && line.rfind("M\t",0)!=0) {
            auto row=util::split(line,'\t');
            if(row.size()!=4 || row[2].empty())continue;
            auto id=uint32_t(strtoul(row[1].c_str(),nullptr,16));
            if(!id)continue;
            if(row[0]=="I"){
                auto it=model.pieces.find(id);
                if(it==model.pieces.end() || it->second.kind=='?' || row[2]=="B")
                    model.pieces[id]={row[2][0],row[3]};
                continue;
            }
            if(row[0]!="O" && row[0]!="P")continue;
            std::vector<uint64_t> kits;
            for(const auto& token:util::split(row[3],',')){
                if(token.size()!=16 || token.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos){kits.clear();break;}
                kits.push_back(strtoull(token.c_str(),nullptr,16));
            }
            if(kits.empty())continue;
            auto& outfit=model.outfits[id];
            if(outfit.name.empty() || !expanded)outfit.name=row[2];
            std::sort(kits.begin(),kits.end());
            // Complete pack definitions can include invisible base layers omitted
            // by drawable-oriented catalogs. Supersede subsets for the same outfit.
            if(expanded && row[0]=="O"){
                for(size_t i=outfit.variants.size();i-- > 0;)
                    if(std::includes(kits.begin(),kits.end(),outfit.variants[i].begin(),outfit.variants[i].end())){
                        outfit.variants.erase(outfit.variants.begin()+i);
                        outfit.partial.erase(outfit.partial.begin()+i);
                    }
            }
            if(std::find(outfit.variants.begin(),outfit.variants.end(),kits)==outfit.variants.end()){
                outfit.variants.push_back(std::move(kits));
                outfit.partial.push_back(row[0]=="P");
            }
        }
    }
};
const Model* lookup(uint64_t key) {
    static const ModelFile base(L"wardrobe-models.tsv"), assets(L"wardrobe-assets.tsv");
    static Model cached;
    static uint64_t cachedKey=0;
    if(key!=cachedKey){
        cached={}; base.read(key,cached,false); assets.read(key,cached,true); cachedKey=key;
    }
    return cached.outfits.empty() && cached.pieces.empty()?nullptr:&cached;
}
const PieceInfo* pieceInfo(const Model* model,uint32_t id) {
    if(!model)return nullptr;
    auto it=model->pieces.find(id);
    return it==model->pieces.end()?nullptr:&it->second;
}
const Outfit* outfitInfo(uint64_t key,uint32_t id){
    auto model=lookup(key);
    if(!model)return nullptr;
    auto it=model->outfits.find(id);
    return it==model->outfits.end()?nullptr:&it->second;
}
const std::vector<uint64_t>* nearestOutfit(const Model& model,const Kits& current) {
    std::set<uint64_t> equipped;
    for (const auto& k:current) equipped.insert(k.packed());
    const std::vector<uint64_t>* best=nullptr;
    size_t bestScore=0;
    for (const auto& entry:model.outfits) for (const auto& variant:entry.second.variants) {
        size_t score=0;
        for (auto v:variant) score+=equipped.count(v);
        if (!best || score>bestScore || (score==bestScore && variant.size()<best->size())) {
            bestScore=score;best=&variant;
        }
    }
    return bestScore || current.empty()?best:nullptr;
}
}
bool bodySlot(uint32_t slot) {
    switch(slot) {
        case 0x560bfb65: case 0x2a7a13a4: case 0x3817131d: case 0x44925bfd: case 0x378ad10c:
        case 0xea24b45e: case 0x96edae5c: case 0xf87ba513: return true;
        default: return false;
    }
}
OutfitSource findOutfitSource(uint32_t outfit,const std::vector<uint32_t>& pieces) {
    if(!outfit && pieces.empty())return {};
    const auto prefix=outfit?util::fmt("O\t%08x\t",outfit):std::string("O\t");
    std::vector<std::string> ids;
    for(auto piece:pieces)ids.push_back(util::fmt("%08x",piece));
    for(const auto* file:{L"wardrobe-assets.tsv",L"wardrobe-models.tsv"}) {
        std::ifstream in(util::dataDir()+file,std::ios::binary);
        std::string line,model;
        while(std::getline(in,line)) {
            if(line.rfind("M\t",0)==0){model=line.substr(2);continue;}
            if(model.empty() || line.rfind(prefix,0)!=0)continue;
            if(!ids.empty()) {
                if(line.find(ids.front())==std::string::npos)continue;
                auto row=util::split(line,'\t');
                if(row.size()!=4)continue;
                const auto kits=util::split(row[3],',');
                if(!std::all_of(ids.begin(),ids.end(),[&](const std::string& id){
                    return std::any_of(kits.begin(),kits.end(),[&](const std::string& kit){return kit.size()==16 && kit.compare(8,8,id)==0;});
                }))continue;
            }
            return {util::modelKey(model),uint32_t(strtoul(line.c_str()+2,nullptr,16))};
        }
    }
    return {};
}
bool isBody(uint64_t key, const Kit& k) {
    auto info=pieceInfo(lookup(key),k.id);
    return bodySlot(k.category) || (info && info->kind=='B');
}
uint32_t coveringOutfit(uint64_t key,const Kits& target) {
    auto model=lookup(key);
    if(!model || target.empty())return 0;
    std::vector<uint64_t> needed;
    for(const auto& k:target)needed.push_back(k.packed());
    std::sort(needed.begin(),needed.end());
    uint32_t best=0;
    size_t minimum=SIZE_MAX;
    for(const auto& entry:model->outfits)for(size_t i=0;i<entry.second.variants.size();++i){
        const auto& variant=entry.second.variants[i];
        if(!entry.second.partial[i] && variant.size()<minimum &&
           std::includes(variant.begin(),variant.end(),needed.begin(),needed.end())){
            best=entry.first;minimum=variant.size();
        }
    }
    return best;
}
bool isGarment(uint64_t key,const Kit& k) {
    if(isBody(key,k))return false;
    if(wardrobe::isCatalogGarment(k.id))return true;
    auto info=pieceInfo(lookup(key),k.id);
    if(info && info->kind!='?')return info->kind=='G';
    return clothingCategory(k.category);
}
bool modelOutfits(uint64_t key,std::vector<uint32_t>& ids){
    ids.clear();auto model=lookup(key);
    if(!model)return false;
    for(const auto& entry:model->outfits)ids.push_back(entry.first);
    return true;
}
size_t modelOutfitVariants(uint64_t key,uint32_t id){
    auto outfit=outfitInfo(key,id);
    return outfit?outfit->variants.size():0;
}
bool modelOutfit(uint64_t key,uint32_t id,Kits& out,size_t variant){
    out.clear();auto outfit=outfitInfo(key,id);
    if(!outfit || variant>=outfit->variants.size())return false;
    for(auto packed:outfit->variants[variant])out.push_back(unpack(packed));
    return !out.empty();
}
bool partialOutfit(uint64_t key,uint32_t id,size_t index) {
    auto outfit=outfitInfo(key,id);
    return outfit && index<outfit->partial.size() && outfit->partial[index];
}
std::string pieceName(uint64_t key,uint32_t id) {
    auto info=pieceInfo(lookup(key),id);
    return info?info->name:std::string();
}
std::string outfitName(uint64_t key,uint32_t id){
    auto outfit=outfitInfo(key,id);
    return outfit?outfit->name:util::fmt("Outfit %08X",id);
}
Kits missingBodyParts(const Snapshot& s,const Kits& original,const Kits& removed) {
    const auto* model=lookup(s.model);
    Kits target=s.kits;
    std::set<uint32_t> present,occupied;
    for(const auto& k:s.kits){present.insert(k.id);if(k.category)occupied.insert(k.category);}
    auto append=[&](const Kit& k) {
        auto info=pieceInfo(model,k.id);
        if((!bodySlot(k.category) && (!info || info->kind!='B')) || present.count(k.id) || (k.category && occupied.count(k.category)))return;
        present.insert(k.id);
        if(k.category)occupied.insert(k.category);
        target.push_back(k);
    };
    // A player's actual wear states take precedence over a definition's defaults.
    for(const auto& k:removed)append(k);
    for(const auto& k:original)append(k);
    if(model) if(const auto* closest=nearestOutfit(*model,s.kits.empty()?original:s.kits))
        for(auto v:*closest) append(unpack(v));
    return target;
}
}
