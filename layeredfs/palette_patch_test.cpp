// SPDX-License-Identifier: ISC
#include "palette_patch.hpp"

#include <cassert>
#include <cstring>
#include <vector>

using namespace LayeredFs;

namespace {

constexpr std::uint64_t BlackId = 0x4a87f0e6f314171eull;
constexpr std::uint32_t IdOffset = 0x108;

std::vector<std::uint8_t> paletteFile(std::uint64_t id, std::size_t size = 0x1700) {
    std::vector<std::uint8_t> file(size, 0xaa);
    std::memcpy(file.data(), "BFFH", 4);
    if (size >= IdOffset + sizeof(id))
        std::memcpy(file.data() + IdOffset, &id, sizeof(id));
    return file;
}

float at(const std::vector<std::uint8_t>& file, std::uint32_t offset, int channel) {
    float value;
    std::memcpy(&value, file.data() + offset + 4 * channel, sizeof(value));
    return value;
}

// Black with Bg (0x1040) and Cursor (0x1460) in the idle half, made active.
PaletteTable* blackTable() {
    auto* table = new PaletteTable{};
    PaletteHalf& half = table->halves[1];
    half.set_count = 1;
    half.sets[0] = {BlackId, IdOffset, 0, 2};
    half.colors[0] = {0x1040, {0.25f, 0.5f, 0.75f}};
    half.colors[1] = {0x1460, {1.0f, 0.0f, 0.5f}};
    table->active = 1;
    return table;
}

} // namespace

int main() {
    // A matching palette gets its colors, and nothing else changes.
    {
        PaletteTable* table = blackTable();
        auto file = paletteFile(BlackId);
        const auto before = file;
        assert(applyPalettePatches(table, file.data(), file.size()));
        assert(at(file, 0x1040, 0) == 0.25f && at(file, 0x1040, 2) == 0.75f);
        assert(at(file, 0x1460, 0) == 1.0f && at(file, 0x1460, 1) == 0.0f);
        for (std::size_t i = 0; i < file.size(); i++) {
            const bool patched = (i >= 0x1040 && i < 0x104c) || (i >= 0x1460 && i < 0x146c);
            assert(patched || file[i] == before[i]);
        }
        assert(table->patched_reads == 1);
        delete table;
    }
    // Another palette, another file type, a short read, the inactive half and no
    // table leave the bytes alone.
    {
        PaletteTable* table = blackTable();
        auto white = paletteFile(0x1234);
        auto copy = white;
        assert(!applyPalettePatches(table, white.data(), white.size()) && white == copy);
        auto other = paletteFile(BlackId);
        std::memcpy(other.data(), "SARC", 4);
        copy = other;
        assert(!applyPalettePatches(table, other.data(), other.size()) && other == copy);
        auto part = paletteFile(BlackId, 0xff);
        copy = part;
        assert(!applyPalettePatches(table, part.data(), part.size()) && part == copy);
        table->active = 0;
        auto file = paletteFile(BlackId);
        copy = file;
        assert(!applyPalettePatches(table, file.data(), file.size()) && file == copy);
        assert(!applyPalettePatches(nullptr, file.data(), file.size()));
        assert(table->patched_reads == 0);
        delete table;
    }
    // A read shorter than a color's offset gets the colors that fit; an ID past
    // the end of the read never matches.
    {
        PaletteTable* table = blackTable();
        auto file = paletteFile(BlackId, 0x1100);
        const auto before = file;
        assert(applyPalettePatches(table, file.data(), file.size()));
        assert(at(file, 0x1040, 1) == 0.5f);
        assert(std::memcmp(file.data() + 0x1050, before.data() + 0x1050, 0xb0) == 0);
        table->halves[1].sets[0].id_offset = 0x10fc;
        file = paletteFile(BlackId, 0x1100);
        assert(!applyPalettePatches(table, file.data(), file.size()));
        delete table;
    }
    // Counts past the color array and the set array stop at their ends.
    {
        PaletteTable* table = blackTable();
        table->halves[1].sets[0] = {BlackId, IdOffset, MaxPaletteColors - 1, 50};
        table->halves[1].colors[MaxPaletteColors - 1] = {0x2000, {2.0f, 2.0f, 2.0f}};
        table->halves[1].set_count = 1000;
        auto file = paletteFile(BlackId, 0x3000);
        assert(applyPalettePatches(table, file.data(), file.size()));
        assert(at(file, 0x2000, 0) == 2.0f);
        delete table;
    }
    return 0;
}
