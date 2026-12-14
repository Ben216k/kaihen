// SPDX-License-Identifier: ISC
#pragma once

#include <cstdint>

// Color patches for the system programs' UI palettes (Layout2/Palettes/*.buip,
// a BFFH file holding Nintendo.Ui.ResModels.PaletteResData). A program reads
// its palette again on every theme or contrast change, so FS can hand it
// edited colors even when the program opened its RomFS before kaiHEN, as the
// HOME Menu does. The resident applies the active set to every RomFS read
// that returns a whole palette file whose palette ID matches one of the set's
// palettes. Each color is three linear floats at a fixed offset in the file.
//
// HEN writes the table in FS heap: a new set goes into the idle half, which
// it then makes active. Readers use the half that is active when they look.
namespace LayeredFs {

constexpr std::uint32_t PaletteFileMagic = 0x48464642; // "BFFH"
constexpr std::uint32_t MaxPaletteSets = 8;
constexpr std::uint32_t MaxPaletteColors = 640;

struct PaletteColor {
    std::uint32_t offset; // in the palette file
    float rgb[3];         // linear
};

struct PaletteSet {
    std::uint64_t id;         // the palette's ID: the u64 at id_offset
    std::uint32_t id_offset;  // in the palette file
    std::uint16_t first;      // into PaletteHalf::colors
    std::uint16_t count;
};

struct PaletteHalf {
    std::uint32_t set_count;
    std::uint32_t reserved;
    PaletteSet sets[MaxPaletteSets];
    PaletteColor colors[MaxPaletteColors];
};

struct PaletteTable {
    std::uint32_t active;      // 0 or 1; a zeroed table patches nothing
    std::uint32_t reserved;
    std::uint64_t patched_reads;
    PaletteHalf halves[2];
};

static_assert(sizeof(PaletteColor) == 16 && sizeof(PaletteSet) == 16);

// Patches @p data, the @p size bytes that one read returned, when they are a
// whole palette file of the active set. Returns true when it patched.
inline bool applyPalettePatches(PaletteTable* table, std::uint8_t* data,
                                std::uint64_t size) {
    std::uint32_t magic;
    if (!table || size < 0x100) return false;
    __builtin_memcpy(&magic, data, sizeof(magic));
    if (magic != PaletteFileMagic) return false;
    const std::uint32_t active =
        __atomic_load_n(&table->active, __ATOMIC_ACQUIRE) & 1;
    const PaletteHalf& half = table->halves[active];
    const std::uint32_t sets = half.set_count < MaxPaletteSets ?
        half.set_count : MaxPaletteSets;
    for (std::uint32_t s = 0; s < sets; s++) {
        const PaletteSet& set = half.sets[s];
        std::uint64_t id;
        if (set.id_offset > size - sizeof(id)) continue;
        __builtin_memcpy(&id, data + set.id_offset, sizeof(id));
        if (id != set.id) continue;
        const std::uint32_t end = static_cast<std::uint32_t>(set.first) + set.count;
        for (std::uint32_t c = set.first; c < end && c < MaxPaletteColors; c++) {
            const PaletteColor& color = half.colors[c];
            if (color.offset <= size - sizeof(color.rgb))
                __builtin_memcpy(data + color.offset, color.rgb, sizeof(color.rgb));
        }
        __atomic_fetch_add(&table->patched_reads, 1, __ATOMIC_RELAXED);
        return true;
    }
    return false;
}

} // namespace LayeredFs
