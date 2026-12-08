#pragma once
#include <cstdint>
#include <vector>

namespace wardrobe::presets {
// Read on the game's script thread. An empty successful catalog is valid.
bool catalog(std::vector<uint32_t>& ids); // global ped preset ids
bool bundles(std::vector<uint32_t>& ids); // outfit ids used by GetIncludedKitsForModel
bool pieces(std::vector<uint32_t>& ids);  // individual kit ids, including body components
bool modelLooks(uint64_t model, std::vector<uint32_t>& ids); // model-local outfit aliases
bool states(uint32_t piece, std::vector<uint32_t>& variants);

// Expand a clothing bundle through this model's aliases, retaining wear states and order.
// False leaves packed empty. A resolved definition still needs to be verified on the ped.
bool resolve(uint32_t outfit, uint64_t model, std::vector<uint64_t>& packed);
// Expand the concrete piece/state or clothing bundle referenced by a named ped preset.
bool resolvePreset(uint32_t preset, uint64_t model, std::vector<uint64_t>& packed);
}
