// SPDX-License-Identifier: GPL-2.0-only
// kaihen-fork: the UI palette patches (../../layeredfs/palette_patch.hpp).
// HEN reads /kaihen/palette.bin when LayeredFS is ready and on ReloadPalette,
// writes it to the table's idle half in FS heap, and makes that half active.
#include "layeredfs_controller.hpp"

#include <cstddef>
#include "layeredfs_heap_channel.hpp"
#include "layeredfs_heap_layout.hpp"
#include "layeredfs_install_plan.hpp"
#include "../../common/sd_writer.hpp"
#include "../../layeredfs/palette_patch.hpp"

namespace {

constexpr char PalettePath[] = "/kaihen/palette.bin";
constexpr Result PathNotFound = MAKERESULT(2, 1);
constexpr Result BadPalette = MAKERESULT(Module_Libnx, LibnxError_BadInput);
constexpr Result NotReady = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);

struct PaletteFile {
    u32 magic;
    u32 version;
    LayeredFs::PaletteHalf half;
};

/// Reads the file into @p file. A missing file is an empty set.
Result readPaletteFile(Handle fs_root, PaletteFile* file) {
    *file = {};
    SdReader reader;
    u64 size = 0;
    Result rc = reader.begin(fs_root, PalettePath, &size);
    if (rc == PathNotFound) return 0;
    if (R_FAILED(rc)) return rc;
    if (size != sizeof(*file)) return BadPalette;
    u64 count = 0;
    R_TRY(reader.read(file, sizeof(*file), &count));
    if (count != sizeof(*file) || file->magic != KAIHEN_PALETTE_MAGIC ||
        file->version != KAIHEN_PALETTE_VERSION ||
        file->half.set_count > LayeredFs::MaxPaletteSets)
        return BadPalette;
    for (u32 index = 0; index < file->half.set_count; index++) {
        const LayeredFs::PaletteSet& set = file->half.sets[index];
        if (static_cast<u32>(set.first) + set.count > LayeredFs::MaxPaletteColors)
            return BadPalette;
    }
    return 0;
}

u32 colorCount(const LayeredFs::PaletteHalf& half) {
    u32 colors = 0;
    for (u32 index = 0; index < half.set_count; index++)
        colors += half.sets[index].count;
    return colors;
}

} // namespace

Result LayeredFsController::loadPalette() {
    if (!installation_ || status_.phase != HenLayeredFsPhase_Ready ||
        !installation_->memoryChannelSafe())
        return NotReady;
    static PaletteFile file;
    R_TRY(readPaletteFile(fs_root_, &file));

    using LayeredFs::PaletteTable;
    const u64 table = installation_->plan()->heap_source +
                      LayeredFsHeapLayout::PaletteOffset;
    const ounce::RetainedMemoryConfig& memory = game_.memoryChannel();
    LayeredFsHeapChannel channel(memory.storage, memory.pointer_offset,
                                 memory.data_offset);
    R_TRY(channel.begin());
    u32 active = 0;
    Result result = channel.read(table + offsetof(PaletteTable, active),
                                 &active, sizeof(active));
    // The idle half: readers only use the active one.
    const u32 idle = (active & 1) ^ 1;
    const u64 half = table + offsetof(PaletteTable, halves) +
                     idle * sizeof(LayeredFs::PaletteHalf);
    const auto* bytes = reinterpret_cast<const u8*>(&file.half);
    static u8 observed[0x1000];
    for (size_t offset = 0; R_SUCCEEDED(result) && offset < sizeof(file.half);
         offset += sizeof(observed)) {
        const size_t size = sizeof(file.half) - offset < sizeof(observed) ?
            sizeof(file.half) - offset : sizeof(observed);
        result = channel.write(half + offset, bytes + offset, size);
        if (R_SUCCEEDED(result))
            result = channel.read(half + offset, observed, size);
        if (R_SUCCEEDED(result) &&
            __builtin_memcmp(bytes + offset, observed, size))
            result = MAKERESULT(Module_Libnx, LibnxError_IoError);
    }
    if (R_SUCCEEDED(result))
        result = channel.write(table + offsetof(PaletteTable, active),
                               &idle, sizeof(idle));
    const Result restore = channel.restore();
    if (R_FAILED(result)) return result;
    if (R_FAILED(restore)) return restore;
    palette_.sets = file.half.set_count;
    palette_.colors = colorCount(file.half);
    return 0;
}

HenPaletteStatus LayeredFsController::reloadPalette() {
    palette_.result = loadPalette();
    writeStatusFile();
    return paletteStatus();
}

HenPaletteStatus LayeredFsController::paletteStatus() {
    HenPaletteStatus status = palette_;
    if (!installation_ || status_.phase != HenLayeredFsPhase_Ready ||
        !installation_->memoryChannelSafe())
        return status;
    const u64 address = installation_->plan()->heap_source +
                        LayeredFsHeapLayout::PaletteOffset +
                        offsetof(LayeredFs::PaletteTable, patched_reads);
    const ounce::RetainedMemoryConfig& memory = game_.memoryChannel();
    LayeredFsHeapChannel channel(memory.storage, memory.pointer_offset,
                                 memory.data_offset);
    if (R_SUCCEEDED(channel.begin())) {
        channel.read(address, &status.patched_reads,
                     sizeof(status.patched_reads));
        channel.restore();
    }
    return status;
}
