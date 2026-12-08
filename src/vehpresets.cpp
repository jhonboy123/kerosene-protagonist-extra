// Kerosene - vehicle presets: police, taxi and news versions, and the factory presets (0.9.2).
//
// In GTA VI a police Lowline isn't a model of its own: it's model `lowline` on its police mod kit (0x5542604E, the
// plain one is 0xA547B790), with a lightbar, sirens, push bar, police rims and livery. The game builds it from a
// preset: applying one of the police kit's presets to a plain Lowline turns it into the police car, kit and parts
// (tested in game 2026-12-06). The presets of every model and which are police / taxi / news come from the game files
// (research\vehicles\NOTES.md) and are listed in vehicles.txt under "Police & Service".
//
// Natives (letilav0/VISE's reading of build 1.0.2.1; the first three checked in game):
//   0xC16C62D9131B10A7 _GET_POSSIBLE_PRESETS_FOR_VEHICLE (vehicle, out*): the presets of the car's current kit, as the
//                      game's managed array (a pointer to it lands in the first cell): {.., count at +0x10, .., 4-byte
//                      hashes from +0x28}
//   0x6641A3E95C5A9BCF _APPLY_VEHICLE_PRESET_BY_HASH (vehicle, preset): kit, parts and livery of that preset
//   0xA94B764BC661FD57 _GET_MOD_ITEMS_ON_VEHICLE (vehicle, out*): the parts fitted now (same array layout)
// Every call is checked with nativeExists first; arrays are read only after VirtualQuery says the memory is there.
#include "kerosene.h"

#include <algorithm>

namespace vpresets {
namespace {
constexpr uint64_t kPossible = 0xC16C62D9131B10A7ull;
constexpr uint64_t kApply = 0x6641A3E95C5A9BCFull;
constexpr uint64_t kItemsOn = 0xA94B764BC661FD57ull;

bool readablePtr(uint64_t p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION mi;
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
            return false;
#endif
    return true;
}

// The game's managed array of 32-bit hashes (seen in game: 4-byte elements from +0x28, the count at +0x10).
std::vector<uint32_t> readHashes(uint64_t arr) {
    std::vector<uint32_t> out;
    if (!readablePtr(arr, 0x28)) return out;
    const uint64_t count = reinterpret_cast<const uint64_t*>(arr)[2];
    if (count == 0 || count > 1024 || !readablePtr(arr + 0x28, size_t(count) * 4)) return out;
    const uint32_t* d = reinterpret_cast<const uint32_t*>(arr + 0x28);
    for (uint64_t i = 0; i < count; ++i)
        if (d[i]) out.push_back(d[i]);
    return out;
}

std::vector<uint32_t> arrayCall(uint64_t native, const Vehicle& v) {
    if (!game::exists(v) || !game::nativeOk(native)) return {};
    alignas(16) uint64_t buf[8] = {};
    vh::invoke<void>(native, v, reinterpret_cast<Any>(buf));
    return readHashes(buf[0]);
}

bool sameSet(std::vector<uint32_t> a, std::vector<uint32_t> b) {
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    return a == b;
}
}  // namespace

bool supported() { return game::nativeOk(kPossible) && game::nativeOk(kApply); }

std::vector<uint32_t> possible(const Vehicle& v) { return arrayCall(kPossible, v); }

std::vector<uint32_t> items(const Vehicle& v) { return arrayCall(kItemsOn, v); }

bool apply(const Vehicle& v, uint32_t preset) {
    if (!game::exists(v) || !preset || !game::nativeOk(kApply)) return false;
    vh::invoke<void>(kApply, v, uint64_t(preset));
    return true;
}

uint32_t kitOf(const Vehicle& v) {
    vmods::Info info;
    return vmods::inspect(v, &info) ? vmods::kit(info) : 0;
}

uint32_t matchParts(const Vehicle& v, const std::vector<uint32_t>& candidates, const std::vector<uint32_t>& parts) {
    for (uint32_t p : candidates) {
        apply(v, p);
        if (sameSet(items(v), parts)) return p;
    }
    return 0;
}

// "name=Police Lowline;preset=0x..;presets=0x..,0x..;items=0x..,0x.." (vehicles.txt's 4th column) and back.
std::string encode(const Setup& s) {
    std::string out;
    auto sep = [&] { if (!out.empty()) out += ";"; };
    auto list = [&](const char* key, const std::vector<uint32_t>& v) {
        if (v.empty()) return;
        sep();
        out += key;
        for (size_t i = 0; i < v.size(); ++i) out += util::fmt(i ? ",0x%08X" : "0x%08X", v[i]);
    };
    if (!s.name.empty()) {
        std::string n = s.name;
        for (char& c : n) if (c == ';' || c == '|' || c == '=') c = ' ';
        out += "name=" + util::trim(n);
    }
    if (s.preset) { sep(); out += util::fmt("preset=0x%08X", s.preset); }
    list("presets=", s.presets);
    list("items=", s.items);
    return out;
}

Setup decode(const std::string& text) {
    Setup s;
    auto list = [](const std::string& val, std::vector<uint32_t>* v) {
        for (const std::string& it : util::split(val, ','))
            if (uint32_t h = uint32_t(strtoull(util::trim(it).c_str(), nullptr, 0))) v->push_back(h);
    };
    for (const std::string& part : util::split(text, ';')) {
        const std::string p = util::trim(part);
        const size_t eq = p.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = util::lower(util::trim(p.substr(0, eq))), val = util::trim(p.substr(eq + 1));
        if (k == "preset") s.preset = uint32_t(strtoull(val.c_str(), nullptr, 0));
        else if (k == "name") s.name = val;
        else if (k == "presets") list(val, &s.presets);
        else if (k == "items") list(val, &s.items);
    }
    return s;
}
}  // namespace vpresets
