#include "wardrobe_look.h"

namespace savedModels {
namespace {
std::string selectedKey;
std::wstring path() { return util::dataDir() + L"saved-models.ini"; }

bool unpackEntry(const std::string& value, Entry& entry) {
    const auto separator = value.find('|', 17);
    if (value.size() < 22 || value[16] != '|' || separator == std::string::npos ||
        value.find_first_not_of("0123456789abcdefABCDEF") != 16) return false;
    entry.model = strtoull(value.substr(0, 16).c_str(), nullptr, 16);
    entry.outfit = value.substr(17, separator - 17);
    entry.name = value.substr(separator + 1);
    return entry.model && entry.outfit.rfind("v2:", 0) == 0 && !entry.name.empty();
}

bool writeEntry(util::Ini& file, const std::wstring& location, const std::string& key, const Entry& entry) {
    file.set(key, util::fmt("%016llX|", entry.model) + entry.outfit + "|" + entry.name);
    return file.save(location, "# Kerosene saved models\n");
}

std::string add(const std::wstring& location, const Entry& entry) {
    util::Ini file;
    file.load(location);
    // Other preferences can refer to an entry. New saves must not reuse a deleted entry's small numeric key.
    FILETIME stamp{};
    GetSystemTimeAsFileTime(&stamp);
    uint64_t number = (uint64_t(stamp.dwHighDateTime) << 32) | stamp.dwLowDateTime;
    std::string key;
    do { key = std::to_string(number++); } while (!file.get(key).empty());
    return writeEntry(file, location, key, entry) ? key : std::string();
}

bool rename(const std::wstring& location, const std::string& key, const std::string& name) {
    util::Ini file;
    Entry entry;
    if (!file.load(location) || !unpackEntry(file.get(key), entry)) return false;
    entry.name = name;
    return writeEntry(file, location, key, entry);
}

bool updateLook(const std::wstring& location,const std::string& key,const wardrobeLook::Snapshot& snapshot) {
    util::Ini file;
    Entry entry;
    if(!snapshot.model || !file.load(location) || !unpackEntry(file.get(key),entry))return false;
    entry.model=snapshot.model;
    entry.outfit=wardrobeLook::encodeOutfit(snapshot.kits);
    return writeEntry(file,location,key,entry);
}

bool eraseEntry(const std::wstring& location,const std::string& key,const std::string& expected) {
    util::Ini file;
    if(expected.empty() || !file.load(location) || file.get(key)!=expected)return false;
    file.kv.erase(std::remove_if(file.kv.begin(),file.kv.end(),[&](const auto& pair){return pair.first==key;}),file.kv.end());
    return file.save(location,"# Kerosene saved models\n");
}

void saveNew() {
    if (jobs::busy()) return util::notify("Wait for the current change to finish");
    wardrobeLook::Snapshot snap;
    std::string why;
    if (!wardrobeLook::read(snap, why)) return util::notify("Could not save this model: %s", why.c_str());
    Entry entry{snap.model, wardrobeLook::encodeOutfit(snap.kits), {}};
    ui::textInput("Name this model", "", [entry](const std::string& input) mutable {
        entry.name = util::trim(input);
        if (entry.name.empty()) return util::notify("Enter a name to save this model");
        if (add(path(), entry).empty()) return util::notify("Could not write saved-models.ini");
        util::notify("Saved %s", entry.name.c_str());
    });
}

void loadNow(const Entry& entry) {
        wardrobeLook::Kits kits;
        if (!wardrobeLook::decodeOutfit(entry.outfit, kits)) return util::notify("This saved outfit could not be read");
        std::string why;
        const auto story=game::basePed();
        const auto owner=storySkin::ownerOf(story);
        const bool ok = owner ? storySkin::chooseOutfit(owner,story,entry.model,kits) : game::setPlayerModel(entry.model, [&](Ped actor) {
            return wardrobeLook::dressModel(actor, entry.model, kits, why);
        });
        if(owner && !ok)why=storySkin::lastError();
        if (ok) util::notify("Loaded %s", entry.name.c_str());
        else util::notify("Could not load %s: %s", entry.name.c_str(), why.empty() ? "model switch failed" : why.c_str());
}
}

bool find(const std::string& key, Entry& entry) {
    util::Ini file;
    return file.load(path()) && unpackEntry(file.get(key),entry);
}
std::vector<std::pair<std::string,Entry>> entries() {
    util::Ini file;
    file.load(path());
    std::vector<std::pair<std::string,Entry>> result;
    for (const auto& row : file.kv) {
        Entry entry;
        if (unpackEntry(row.second,entry)) result.emplace_back(row.first,std::move(entry));
    }
    return result;
}
void loadKey(const std::string& key) {
    Entry entry;
    if(find(key,entry))loadNow(entry);
}

void addToMenu(int pedsMenu) {
    const int list = ui::create("Saved Models", "model_changer");
    const int details = ui::create("Saved Model", "model_changer");
    const int confirmDelete=ui::create("Delete Model","model_changer");
    ui::get(pedsMenu).action("Save Model", "Name and save your current model and outfit.", saveNew)
        .link("Saved Models", list, "Load, update, rename or delete your saved models.");
    ui::get(list).rebuild = [details](ui::Menu& menu) {
        for (const auto& [key,entry] : entries()) {
            menu.link(entry.name, details, peds::nameOf(entry.model), [id=key] { selectedKey=id; });
        }
        if (menu.items.empty()) menu.info("No saved models", "Choose Save Model in Peds to add one.");
    };
    ui::get(details).rebuild = [confirmDelete](ui::Menu& menu) {
        util::Ini file;
        Entry entry;
        file.load(path());
        if (!unpackEntry(file.get(selectedKey), entry)) {
            menu.title = "Saved Model";
            menu.info("Model unavailable", "Return to Saved Models.");
            return;
        }
        menu.title = entry.name;
        menu.action("Load Model", "Play as this model wearing its saved outfit.", [entry] {
            jobs::post("Loading saved model",[entry]{loadNow(entry);});
        })
            .action("Save Current","Replace this entry with your current model and outfit, keeping its name.",[key=selectedKey,name=entry.name]{
                if(jobs::busy())return util::notify("Wait for the current change to finish");
                wardrobeLook::Snapshot current;
                std::string why;
                if(!wardrobeLook::read(current,why))return util::notify("Could not read the current outfit: %s",why.c_str());
                if(!updateLook(path(),key,current))return util::notify("Could not update this saved model");
                util::notify("Updated %s",name.c_str());
                ui::refresh();
            })
            .action("Rename", "Change this model's name.", [key=selectedKey, name=entry.name] {
                ui::textInput("Rename model", name, [key](const std::string& input) {
                    const auto name = util::trim(input);
                    if (name.empty()) return util::notify("Enter a name to rename this model");
                    if (!rename(path(), key, name)) return util::notify("Could not rename this model");
                    util::notify("Renamed to %s", name.c_str());
                    ui::refresh();
                });
            }).link("Delete",confirmDelete,"Delete this saved entry.");
    };
    ui::get(confirmDelete).rebuild=[](ui::Menu& menu){
        util::Ini file;
        file.load(path());
        Entry entry;
        const auto key=selectedKey,value=file.get(key);
        menu.action("Cancel","Return to the saved model.",[]{ui::pop();});
        if(!unpackEntry(value,entry))return;
        menu.action("Delete "+entry.name,"Permanently remove this entry from Saved Models.",[key,value,name=entry.name]{
            if(!eraseEntry(path(),key,value))return util::notify("This entry changed. Reopen it to delete.");
            ui::pop();
            ui::pop();
            util::notify("Deleted %s",name.c_str());
        });
    };
}

// Exercises the file format and the dressing path on a disposable actor.
void test(const wardrobeLook::Snapshot& actor) {
    wchar_t temporary[MAX_PATH]{};
    if (!GetTempFileNameW(util::dataDir().c_str(), L"ksm", 0, temporary)) return;
    Entry entry{actor.model, wardrobeLook::encodeOutfit(actor.kits), "Test look"};
    const std::string first = add(temporary, entry), second = add(temporary, entry);
    const bool renamed = !first.empty() && first != second && rename(temporary, first, "Look | 2");
    util::Ini file;
    file.load(temporary);
    Entry updated, untouched;
    bool persisted = renamed && unpackEntry(file.get(first), updated) && unpackEntry(file.get(second), untouched)
        && updated.name == "Look | 2" && untouched.name == entry.name && updated.model == actor.model
        && updated.outfit == entry.outfit && file.kv.size() == 2;
    wardrobeLook::Kits kits;
    std::string why;
    auto stripped = actor.kits;
    const auto garment = std::find_if(stripped.begin(), stripped.end(),
        [&](const wardrobeLook::Kit& k) { return wardrobeLook::isGarment(actor.model, k); });
    bool changed = false;
    if (garment != stripped.end()) {
        stripped.erase(garment);
        changed = wardrobeLook::apply(actor, stripped, why);
    }
    wardrobeLook::Snapshot after;
    bool dressed = persisted && wardrobeLook::decodeOutfit(updated.outfit, kits) &&
        wardrobeLook::dressModel(actor.ped, actor.model, kits, why);
    WAIT(700);
    bool exact = dressed && wardrobeLook::reread(actor, after, why) && wardrobeLook::same(actor.kits, after.kits);
    wardrobeLook::Snapshot replacement=actor;
    replacement.kits=stripped;
    const bool saved=updateLook(temporary,first,replacement) && file.load(temporary) &&
        unpackEntry(file.get(first),updated) && updated.name=="Look | 2" &&
        updated.outfit==wardrobeLook::encodeOutfit(stripped) && unpackEntry(file.get(second),untouched) &&
        untouched.outfit==entry.outfit;
    const bool deleted=saved && eraseEntry(temporary,first,file.get(first)) && file.load(temporary) &&
        file.get(first).empty() && file.kv.size()==1 && unpackEntry(file.get(second),untouched) && untouched.name==entry.name;
    DeleteFileW(temporary);
    util::log("saved models edit test: update=%d delete=%d sibling=%d",saved,deleted,untouched.outfit==entry.outfit);
    util::log("saved models test: persisted=%d changed=%d restored=%d parts=%zu %s", persisted, changed, exact, actor.kits.size(), why.c_str());
}
}
