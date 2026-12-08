#include "kerosene.h"

namespace physique {
namespace {
constexpr uint32_t kJason = 0x072B3FF4u, kLucia = 0xD058819Fu;
constexpr uint32_t kShapeCategory = 0x1E047664u; // bodyshapeoverride
constexpr uint64_t kJasonModel = 0xFBF1DAE41545B75Dull, kLuciaModel = 0x6B13B6B43F959856ull;
const std::vector<std::string> kLevels = {"Low", "Medium", "High", "Maximum"};
int selectedFat = 0, selectedMuscle = 0;

struct WornKit {
    uint32_t id, state, category, flags;
    uint64_t packed() const { return (uint64_t(state) << 32) | id; }
};
struct FitnessEntry {
    int id;
    uint32_t outfit;
    int muscleValue, fatValue, strength, weight;
};
static_assert(sizeof(FitnessEntry) == 24 && sizeof(WornKit) == 16);

uint32_t character(Ped ped) {
    if (getGameVersion() != KEROSENE_GAME_BUILD || !game::exists(ped)) return 0;
    const uint64_t model = game::modelOf(ped);
    const auto owner = vh::invoke<uint32_t>(0x6BB683FC651CCE47ull, game::player());
    if ((owner == kJason && model == kJasonModel) || (owner == kLucia && model == kLuciaModel)) return owner;
    return 0;
}
bool readBytes(uintptr_t address, void* dest, size_t size) {
    SIZE_T copied = 0;
    return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), dest, size, &copied) && copied == size;
}
// In 1.0.2.1 the native's GC array stores count, capacity and stride at +8
// and its first element at +0x28. Copy it before another native or a yield.
template<typename T> std::vector<T> arrayItems(uintptr_t address, uint32_t limit) {
    uint32_t meta[3]{};
    if (!address || !readBytes(address+8, meta, sizeof(meta)) || !meta[0] || meta[0] > limit ||
        meta[0] > meta[1] || meta[2] != sizeof(T)) return {};
    std::vector<T> out(meta[0]);
    if (!readBytes(address+0x28, out.data(), out.size() * sizeof(T))) return {};
    return out;
}
std::vector<WornKit> worn(Ped p) {
    return arrayItems<WornKit>(vh::invoke<uintptr_t>(0x21657BA953693A3Bull, p), 256);
}
uint64_t currentShape(const std::vector<WornKit>& kits) {
    uint64_t shape = 0;
    for (const auto& k : kits) if (k.category == kShapeCategory) {
        if (shape) return 0;
        shape = k.packed();
    }
    return shape;
}
int strength(uint32_t owner) {
    const auto profile = owner == kJason ? 0x257E5BACu : 0x2FE5AF54u;
    switch (vh::invoke<int>(0x5BEA2E0B99571F5Aull, profile, 29)) {
        case 40: return 0; case 60: return 1; case 80: return 2;
        case 90: return owner == kLucia ? 3 : -1;
        case 100: return owner == kLucia ? 4 : 3;
        default: return -1;
    }
}
uint64_t shapeFor(uint32_t owner, int muscle, int weight) {
    if (muscle < 0 || weight < 0 || weight >= int(kLevels.size())) return 0;
    int found = 0;
    auto address = vh::invoke<uintptr_t>(0x2F989D7004B07C3Full, owner, muscle, weight, &found);
    FitnessEntry entry{};
    if (!found || !readBytes(address, &entry, sizeof(entry)) || entry.strength != muscle || entry.weight != weight) return 0;
    uintptr_t arr = 0;
    const auto model = owner == kLucia ? kLuciaModel : kJasonModel;
    if (!vh::invoke<bool>(0x417DA746507A12C5ull, entry.outfit, model, &arr)) return 0;
    auto kits = arrayItems<uint64_t>(arr, 8);
    uint64_t shape = 0;
    for (const auto kit : kits) if (vh::invoke<uint32_t>(0xDD880D8F2B9452E2ull, uint32_t(kit)) == kShapeCategory) {
        if (shape) return 0;
        shape = kit;
    }
    return shape;
}
struct Shape {
    uint64_t kit = 0;
    int muscle = -1, fat = -1;
    int level(Axis axis) const { return axis == Axis::Muscle ? muscle : fat; }
};
struct Baseline {
    Shape original, applied;
    void remember(Shape before, Shape next) {
        if (!original.kit) original = before;
        applied = next;
    }
};
Baseline baselines[2];
std::vector<Shape> shapes(uint32_t owner) {
    std::vector<Shape> result;
    for (int m = 0; m <= 4; ++m)
        for (int f = 0; f < int(kLevels.size()); ++f)
            if (auto kit = shapeFor(owner, m, f)) result.push_back({kit, m, f});
    return result;
}
Shape identify(uint32_t owner, const std::vector<Shape>& table, uint64_t kit, bool allowStoryFallback=false) {
    const auto& last = baselines[owner == kLucia].applied;
    if (kit && kit == last.kit) return last;
    // The title reuses certain meshes for multiple muscle/fat combinations.
    // For a pre-existing look prefer the matching row closest to the story stats.
    const auto profile = owner == kJason ? 0x257E5BACu : 0x2FE5AF54u;
    int fat = vh::invoke<int>(0x5BEA2E0B99571F5Aull, profile, 14);
    int preferredMuscle = strength(owner);
    Shape best{kit};
    int bestScore = INT_MAX;
    for (auto row : table) if (row.kit == kit || allowStoryFallback) {
        int found = 0;
        auto ptr = vh::invoke<uintptr_t>(0x2F989D7004B07C3Full, owner, row.muscle, row.fat, &found);
        FitnessEntry e{};
        if (!found || !readBytes(ptr, &e, sizeof(e))) continue;
        int score = (row.kit == kit ? 0 : 100000) + 1000 * std::abs(row.muscle - preferredMuscle) + std::abs(e.fatValue - fat);
        if (score < bestScore) { best = row; bestScore = score; }
    }
    return best;
}
struct Collection {
    uint32_t handle = vh::invoke<uint32_t>(0xF3C87E2F9F2FF6B1ull);
    ~Collection() { if ((handle & 0xFFFF) != 0xFFFF) vh::invoke<void>(0x8D7FC24751107432ull, handle); }
    bool fill(const std::vector<WornKit>& kits, uint64_t shape) {
        if ((handle & 0xFFFF) == 0xFFFF) return false;
        for (const auto& k : kits) {
            uint64_t item = k.category == kShapeCategory ? shape : k.packed();
            if (!vh::invoke<bool>(0x702229C7017811F7ull, handle, item)) return false;
        }
        return true;
    }
    bool wear(Ped p, bool& pending) {
        bool ok = vspawn::wearCollection(p, handle, pending);
        if (pending) handle = 0xFFFF; // the streaming task still owns a reference
        return ok;
    }
};
std::vector<uint64_t> otherKits(const std::vector<WornKit>& kits) {
    std::vector<uint64_t> rest;
    for (const auto& k : kits) if (k.category != kShapeCategory) rest.push_back(k.packed());
    std::sort(rest.begin(), rest.end());
    return rest;
}
}

uint64_t luciaFitnessShape(uint64_t original, int muscle, int fat) {
    if (muscle < 0 || fat < 0) {
        const auto baseline = identify(kLucia, shapes(kLucia), original, true);
        if (muscle < 0) muscle = baseline.muscle;
        if (fat < 0) fat = baseline.fat;
    }
    return shapeFor(kLucia, muscle, fat);
}

std::vector<int> luciaLevels(uint64_t original, Axis axis, int other) {
    const auto table = shapes(kLucia);
    const auto otherAxis = axis == Axis::Muscle ? Axis::Fat : Axis::Muscle;
    if (other < 0) other = identify(kLucia, table, original, true).level(otherAxis);
    std::vector<int> result;
    for (const auto& shape : table)
        if (shape.level(otherAxis) == other) result.push_back(shape.level(axis));
    return result;
}

void change(Axis axis, int level) { // -1 restores this axis for the current protagonist
    const Ped p = game::me();
    const uint32_t owner = character(p);
    if (!owner) return util::notify("Switch to story Jason or Lucia first");
    const int donor = protagonist::activeBody();
    if (donor >= 0) return protagonist::changeFitness(donor, axis, level);
    const auto before = worn(p);
    const auto original = currentShape(before);
    if (!original) return util::notify("Current body shape is unavailable");
    auto& saved = baselines[owner == kLucia];
    if (saved.applied.kit != original) saved = {};
    if (level == -1 && !saved.original.kit) return util::notify("No body shape to restore");
    auto table = shapes(owner);
    auto current = identify(owner, table, original);
    bool restore = level == -1;
    if (restore) level = saved.original.level(axis);
    int m = axis == Axis::Muscle ? level : current.muscle;
    if (m < 0 && axis == Axis::Fat) m = strength(owner);
    int f = axis == Axis::Fat ? level : current.fat;
    uint64_t target = 0;
    for (auto row : table) if (row.muscle == m && row.fat == f) target = row.kit;
    // Older/non-table outfits may have no identifiable baseline for Restore.
    if (!target && restore && saved.original.level(axis) < 0) target = saved.original.kit;
    if (!target) return util::notify("No matching body shape for this character");
    Shape next{target, m, f};
    if (target == original) {
        if (current.muscle == m && current.fat == f) return util::notify("Already wearing that body shape");
        saved.remember(current, next);
        return util::notify("Level selected; the game uses the same visual shape");
    }
    Collection backup, edit;
    if (!backup.fill(before, original) || !edit.fill(before, target))
        return util::notify("Could not prepare the current outfit for a body change");
    const auto rest = otherKits(before);
    bool pending = false;
    const bool ok = edit.wear(p, pending);
    if (game::me() != p || character(p) != owner) return util::notify("Character changed during the body update");
    if (pending) {
        saved.remember(current, next);
        return util::notify("Outfit still streaming; check the result before changing it again");
    }
    auto after = worn(p);
    if (!ok || currentShape(after) != target || otherKits(after) != rest) {
        util::log("body change: wanted %08X, worn %08X, kits %zu -> %zu", uint32_t(target), uint32_t(currentShape(after)), before.size(), after.size());
        if (currentShape(after) != original || otherKits(after) != rest) {
            const bool restored = backup.wear(p, pending);
            if (pending) return util::notify("The original outfit is still streaming");
            after = worn(p);
            if (!restored || currentShape(after) != original || otherKits(after) != rest)
                return util::notify("Body change failed and the original outfit could not be verified");
        }
        return util::notify("The game kept the original look");
    }
    saved.remember(current, next);
    const char* name = axis == Axis::Muscle ? "Muscle" : "Body Fat";
    util::log("body change: %08X -> %08X, other %zu kits verified; %s muscle=%d fat=%d",
              uint32_t(original), uint32_t(target), rest.size(), name, m, f);
    util::notify("%s: %s %s", owner == kJason ? "Jason" : "Lucia", name, restore ? "restored" : "applied");
}

void inspect() {
    auto p = game::me();
    auto who = character(p);
    auto gear = worn(p);
    for (auto owner : {kJason, kLucia}) {
        auto table = shapes(owner);
        std::string counts;
        for (int f = 0; f < int(kLevels.size()); ++f) {
            std::string choices;
            for (auto row : table) if (row.fat == f) choices += std::to_string(row.muscle);
            counts += " fat" + std::to_string(f) + "=" + choices;
        }
        util::log("body table: %s%s", owner == kJason ? "Jason" : "Lucia", counts.c_str());
        if (owner == who) {
            auto kit = currentShape(gear);
            auto row = identify(owner, table, kit);
            util::log("body equipped: %s kit=%08X muscle=%d fat=%d others=%zu", who == kLucia ? "Lucia" : "Jason",
                      uint32_t(kit), row.muscle, row.fat, otherKits(gear).size());
        }
    }
}

int buildMenu(Axis axis) {
    const bool muscle = axis == Axis::Muscle;
    const int id = ui::create(muscle ? "Muscle" : "Body Fat", muscle ? "player_muscle" : "player_body_fat");
    ui::get(id).rebuild = [axis, muscle](ui::Menu& menu) {
        auto owner = character(game::me());
        if (!owner) { menu.info("Switch to story Jason or Lucia", ""); return; }
        const int donor = protagonist::activeBody();
        if (donor >= 0) {
            const char* name = muscle ? "Muscle" : "Body Fat";
            const auto levels = protagonist::fitnessOptions(donor, axis);
            const int current = protagonist::fitnessLevel(donor, axis);
            auto& selection = muscle ? selectedMuscle : selectedFat;
            selection = 0;
            auto label = [muscle](int value) {
                if (value < 0) return std::string("Original");
                return muscle ? "Level " + std::to_string(value + 1) : kLevels.at(value);
            };
            std::vector<std::string> labels;
            for (const int level : levels) {
                if (level == current) selection = int(labels.size());
                labels.push_back(label(level));
            }
            menu.info("Current", "", [donor, axis, label] {
                return std::string(donor == 0 ? "Vicky / " : "Mandy / ") + label(protagonist::fitnessLevel(donor, axis));
            });
            auto submit = [donor, axis](int level) {
                jobs::post("Updating body shape", [donor, axis, level] { protagonist::changeFitness(donor, axis, level); });
            };
            if (!levels.empty()) {
                menu.list(name, &selection, labels, "Available levels for the other body setting.")
                    .action(muscle ? "Apply Muscle" : "Apply Body Fat", "Keep the other body setting and your clothing.",
                            [levels, muscle, submit]{ submit(levels.at(muscle ? selectedMuscle : selectedFat)); });
            } else menu.info("No matching levels", "Body shape data is unavailable for this combination.");
            menu.action("Restore Original", "Restore this setting and keep the other body setting.", [submit]{ submit(-1); });
            return;
        }
        auto table = shapes(owner);
        auto current = identify(owner, table, currentShape(worn(game::me())));
        auto& selection = muscle ? selectedMuscle : selectedFat;
        int other = muscle ? current.fat : current.muscle;
        if (other < 0 && !muscle) other = strength(owner);
        std::vector<int> choices;
        std::vector<std::string> labels;
        selection = 0;
        for (auto row : table) {
            if ((muscle ? row.fat : row.muscle) != other) continue;
            int level = row.level(axis);
            if (level == current.level(axis)) selection = int(choices.size());
            choices.push_back(level);
            labels.push_back(muscle ? "Level " + std::to_string(level + 1) : kLevels[level]);
        }
        auto submit = [axis, owner](int level) {
            jobs::post("Updating body shape", [axis, owner, level] {
                if (owner != character(game::me())) return util::notify("Reopen the menu for the current character");
                change(axis, level);
            });
        };
        if (choices.empty()) menu.info("Current body shape unavailable", "Try a story outfit for this protagonist.");
        else {
            menu.list(muscle ? "Muscle" : "Body Fat", &selection, labels, "Select a level, then apply it.")
                .action(muscle ? "Apply Muscle" : "Apply Body Fat", "Keep the other body setting and your clothing.",
                        [choices, muscle, submit] { submit(choices.at(muscle ? selectedMuscle : selectedFat)); });
        }
        menu.action("Restore Original", "Restore this setting to its original level for this session.", [submit] {submit(-1);});
    };
    return id;
}
}
