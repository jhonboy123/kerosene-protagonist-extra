#include "kerosene.h"
#include "wardrobe_presets.h"
#include <array>

namespace wardrobe::presets {
namespace {
// Xbox Series 1.0.2.1: preset, bundle and single-piece keys live in three
// different registries. The native lookups are at 014739B0, 03E479A0 and
// 00065FB0 respectively. Presets cannot be expanded as though they were bundles.
constexpr size_t kPresetGroups = 0x0AB567B8;
constexpr size_t kBundleBanks = 0x0AB5672C;
constexpr size_t kPieceBanks = 0x0AB566BC;
struct Groups { uint32_t count, padding; uintptr_t address; };
struct Bank {
    uintptr_t vtable;
    uint32_t capacity, count;
    uintptr_t dense;
    Groups groups;
    uint8_t ready, padding[7];
};
static_assert(sizeof(Bank) == 0x30 && sizeof(Groups) == 0x10);

uintptr_t image() {
    return getGameVersion() == KEROSENE_GAME_BUILD ? reinterpret_cast<uintptr_t>(getGameBase()) : 0;
}
bool read(uintptr_t address, void* data, size_t size) {
    SIZE_T got = 0;
    return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                                        data, size, &got) && got == size;
}
uint32_t word(const uint8_t* src) {
    uint32_t value;
    memcpy(&value, src, sizeof(value));
    return value;
}
template<typename T> void unique(std::vector<T>& values) {
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
}
bool lookup(Groups groups, size_t entrySize, uint32_t id, std::array<uint8_t, 32>& record) {
    if (!groups.address || !groups.count || groups.count > 65536 || (groups.count & (groups.count - 1))) return false;
    const size_t stride = 16 + 16 * entrySize;
    const uint32_t mask = groups.count - 1;
    std::array<uint8_t, 0x210> bytes;
    for (uint32_t probe = 0; probe < groups.count; ++probe) {
        const uint32_t index = ((id >> 7) + probe) & mask;
        if (!read(groups.address + size_t(index) * stride, bytes.data(), stride)) return false;
        for (size_t s = 0; s < 16; ++s) {
            if (bytes[s] != (id & 0x7f)) continue;
            const auto entry = bytes.data() + 16 + s * entrySize;
            if (word(entry) == id) { memcpy(record.data(), entry, entrySize); return true; }
        }
        if (std::find(bytes.begin(), bytes.begin() + 16, uint8_t{0x80}) != bytes.begin() + 16) break;
    }
    return false;
}

// Ctrl bytes >= 0x80 represent vacant/deleted slots. Occupied slots store
// seven hash bits in ctrl; cross-checking it catches a bad table/offset.
template<typename Visit> bool visitGroups(Groups groups, size_t entrySize, Visit visit) {
    if (!groups.count) return true;
    if (!groups.address || groups.count > 65536 || (groups.count & (groups.count - 1))) return false;
    const size_t stride = 16 + 16 * entrySize;
    constexpr size_t batch = 64;
    std::vector<uint8_t> block(stride * batch);
    for (size_t g = 0; g < groups.count; g += batch) {
        size_t count = (std::min)(batch, size_t(groups.count) - g);
        if (!read(groups.address + g * stride, block.data(), count * stride)) return false;
        for (size_t n = 0; n < count; ++n) {
            const auto group = block.data() + n * stride;
            for (size_t slot = 0; slot < 16; ++slot) {
                if (group[slot] >= 0x80) continue;
                const auto entry = group + 16 + slot * entrySize;
                const auto id = word(entry);
                if ((id & 0x7f) != group[slot]) return false;
                if (id && !visit(id, entry)) return false;
            }
        }
    }
    return true;
}
bool banks(size_t offset, std::vector<Bank>& out) {
    auto base = image();
    uint32_t count = 0;
    uintptr_t address = 0;
    if (!base || !read(base + offset, &count, sizeof(count)) || !count || count > 2 ||
        !read(base + offset + 4, &address, sizeof(address))) return false;
    out.resize(count);
    if (!read(address, out.data(), count * sizeof(Bank))) return false;
    for (const auto& bank : out)
        if (bank.count > bank.capacity || bank.capacity > 1000000) return false;
    return true;
}
bool bankKeys(size_t offset, bool firstOnly, std::vector<uint32_t>& out) {
    out.clear();
    std::vector<Bank> tables;
    if (!banks(offset, tables) || tables[0].ready != 1) return false;
    std::vector<uint32_t> result;
    for (auto& b : tables) {
        if (b.ready == 1 && !visitGroups(b.groups, 12, [&](uint32_t id, const uint8_t* entry) {
            if (word(entry + 4) >= b.count) return false;
            result.push_back(id);
            return true;
        })) return false;
        if (firstOnly) break;
    }
    unique(result);
    out.swap(result);
    return true;
}

struct ArrayHeader { uint32_t count, capacity, stride, flags; };
bool copyArray(uintptr_t object, size_t minStride, size_t maxStride, ArrayHeader& hdr, std::vector<uint8_t>& dest) {
    if (!object || !read(object + 8, &hdr, sizeof(hdr)) || hdr.count > hdr.capacity || hdr.count > 32768) return false;
    if (hdr.count && (hdr.stride < minStride || hdr.stride > maxStride || (hdr.flags & 1))) return false;
    dest.resize(size_t(hdr.count) * hdr.stride);
    return dest.empty() || read(object + 0x28, dest.data(), dest.size());
}

bool children(uint32_t id, uint64_t model, const Bank* explicitBank, std::vector<uint8_t>& data) {
    if (explicitBank) {
        std::array<uint8_t, 32> entry;
        if (!explicitBank->dense || !lookup(explicitBank->groups, 12, id, entry)) return false;
        const uint32_t index = word(entry.data() + 4);
        if (index >= explicitBank->count) return false;
        const uintptr_t row = explicitBank->dense + size_t(index) * 0x50;
        uintptr_t list = 0;
        uint32_t count = 0;
        if (!read(row + 0x3c, &count, sizeof(count)) || !count || count > 32768 ||
            !read(row + 0x40, &list, sizeof(list))) return false;
        data.resize(size_t(count) * 8);
        return read(list, data.data(), data.size());
    }
    uintptr_t array = 0;
    ArrayHeader header{};
    return vh::invoke<bool>(0x417DA746507A12C5ull, id, model, &array) && copyArray(array, 8, 8, header, data);
}
bool expand(uint32_t id, uint64_t model, const Bank* explicitBank, unsigned bankIndex,
            std::vector<uint32_t>& path, size_t& visited, std::vector<uint64_t>& out) {
    if (path.size() >= 64 || ++visited > 16384 || std::find(path.begin(), path.end(), id) != path.end()) return false;
    std::vector<uint8_t> data;
    if (!children(id, model, explicitBank, data) || data.empty()) return false;
    path.push_back(id);
    for (size_t i = 0; i < data.size(); i += 8) {
        const auto item = word(data.data() + i);
        const auto state = word(data.data() + i + 4);
        if (!item) return false;
        if (vh::invoke<bool>(0x28E82D6395957260ull, bankIndex, item)) {
            if (!expand(item, model, explicitBank, bankIndex, path, visited, out)) return false;
        } else {
            if (!vh::invoke<bool>(0xE1E167B6AC1CD34Eull, bankIndex, item) || out.size() >= 16384) return false;
            out.push_back((uint64_t(state) << 32) | item);
        }
    }
    path.pop_back();
    return true;
}
}

bool catalog(std::vector<uint32_t>& ids) {
    ids.clear();
    auto base = image();
    Groups groups{};
    if (!base || !read(base + kPresetGroups, &groups, sizeof(groups))) return false;
    std::vector<uint32_t> result;
    if (!visitGroups(groups, 0x20, [&](uint32_t id, const uint8_t*) {
        result.push_back(id);
        return true;
    })) return false;
    unique(result);
    ids.swap(result);
    return true;
}
bool bundles(std::vector<uint32_t>& ids) {
    // The title resolves the model alias then calls the bundle lookup with bank zero.
    return bankKeys(kBundleBanks, true, ids);
}
bool pieces(std::vector<uint32_t>& ids) { return bankKeys(kPieceBanks, false, ids); }
bool modelLooks(uint64_t model, std::vector<uint32_t>& ids) {
    ids.clear();
    if (!image() || !model) return false;
    ArrayHeader head{};
    std::vector<uint8_t> copy;
    if (!copyArray(vh::invoke<uintptr_t>(0xE8BF3A800EA89901ull, model), 8, 32, head, copy)) return false;
    for (size_t i = 0; i < copy.size(); i += head.stride) {
        const auto alias = word(copy.data() + i);
        if (alias) ids.push_back(alias);
    }
    unique(ids);
    return true;
}
bool states(uint32_t piece, std::vector<uint32_t>& variants) {
    variants.clear();
    std::vector<Bank> tables;
    if (!piece || !banks(kPieceBanks, tables)) return false;
    std::vector<uint32_t> result;
    for (const auto& bank : tables) {
        if (bank.ready != 1 || !bank.groups.count) continue;
        std::array<uint8_t, 32> entry;
        if (!lookup(bank.groups, 12, piece, entry)) continue;
        const auto denseIndex = word(entry.data() + 4);
        if (denseIndex >= bank.count || !bank.dense) return false;
        const auto rec = bank.dense + size_t(denseIndex) * 0x58;
        uint32_t count = 0;
        uintptr_t list = 0;
        if (!read(rec + 0xc, &count, sizeof(count)) || !read(rec + 0x10, &list, sizeof(list)) ||
            count > 4096 || (count && !list)) return false;
        std::vector<uint8_t> data(size_t(count) * 0xb8);
        if (count && !read(list, data.data(), data.size())) return false;
        for (size_t i = 0; i < data.size(); i += 0xb8) result.push_back(word(data.data() + i));
    }
    unique(result);
    variants.swap(result);
    return !variants.empty();
}
bool resolve(uint32_t outfit, uint64_t model, std::vector<uint64_t>& packed) {
    packed.clear();
    if (!image() || !model || !outfit) return false;
    std::vector<uint32_t> path;
    std::vector<uint64_t> expanded;
    size_t visited = 0;
    if (!expand(outfit, model, nullptr, 0, path, visited, expanded) || expanded.empty()) return false;
    packed.swap(expanded);
    return true;
}
bool resolvePreset(uint32_t preset, uint64_t model, std::vector<uint64_t>& packed) {
    packed.clear();
    const auto base = image();
    Groups groups{};
    std::array<uint8_t, 32> record{};
    if (!base || !model || !preset || !read(base + kPresetGroups, &groups, sizeof(groups)) ||
        !lookup(groups, 0x20, preset, record)) return false;
    // REQUEST_OUTFIT_NAMED (03E97600) gets key+4 from the registry; the
    // offsets below are relative to the beginning of the entry, including key.
    const unsigned bank = record[0xc] ^ 1u;
    const auto id = word(record.data() + 0x10);
    const auto state = word(record.data() + 0x14);
    std::vector<Bank> pieceBanks, bundleBanks;
    if (!id || !banks(kPieceBanks, pieceBanks) || bank >= pieceBanks.size() || pieceBanks[bank].ready != 1) return false;
    if (vh::invoke<bool>(0xE1E167B6AC1CD34Eull, bank, id)) {
        packed.push_back((uint64_t(state) << 32) | id);
        return true;
    }
    if (!bank) return resolve(id, model, packed);
    if (!banks(kBundleBanks, bundleBanks) || bank >= bundleBanks.size() || bundleBanks[bank].ready != 1) return false;
    std::vector<uint32_t> path;
    std::vector<uint64_t> expanded;
    size_t visited = 0;
    if (!expand(id, model, &bundleBanks[bank], bank, path, visited, expanded) || expanded.empty()) return false;
    packed.swap(expanded);
    return true;
}
}
