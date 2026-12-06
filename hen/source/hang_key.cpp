// SPDX-License-Identifier: GPL-2.0-only
#include "hang_key.hpp"

#include "../../common/sd_writer.hpp"

namespace {

constexpr u64 Combo = HidNpadButton_L | HidNpadButton_R | HidNpadButton_ZL |
                      HidNpadButton_ZR | HidNpadButton_Plus;
constexpr s64 CheckNs = 100'000'000;
constexpr u32 HeldChecks = 30; // 3 seconds
/// Migration's policy allows priorities 24 to 63; game arming's loop runs at
/// HEN's main priority, and this one sits above it.
constexpr int Priority = 0x2b;
constexpr size_t StackSize = 0x4000;
constexpr char RecordPath[] = "/kaihen/hang/hen.txt";

constexpr HidNpadIdType Ids[] = {
    HidNpadIdType_No1, HidNpadIdType_No2, HidNpadIdType_No3,
    HidNpadIdType_No4, HidNpadIdType_No5, HidNpadIdType_No6,
    HidNpadIdType_No7, HidNpadIdType_No8, HidNpadIdType_Handheld,
};

u64 heldButtons() {
    u64 buttons = 0;
    for (const HidNpadIdType id : Ids) {
        HidNpadSystemExtState state = {};
        if (hidGetNpadStatesSystemExt(id, &state, 1) == 1 &&
            (state.attributes & HidNpadAttribute_IsConnected)) {
            buttons |= state.buttons;
        }
    }
    return buttons;
}

u64 serviceName(const char* name) {
    u64 encoded = 0;
    for (int i = 0; i < 8 && name[i]; i++) {
        encoded |= static_cast<u64>(static_cast<u8>(name[i])) << (8 * i);
    }
    return encoded;
}

/// Appends text and numbers to a fixed line buffer.
struct Text {
    char bytes[512] = {};
    size_t size = 0;

    void add(const char* text) {
        while (*text && size + 1 < sizeof(bytes)) bytes[size++] = *text++;
    }
    void hex(u64 value, int digits) {
        for (int shift = (digits - 1) * 4; shift >= 0; shift -= 4) {
            if (size + 1 < sizeof(bytes)) bytes[size++] = "0123456789abcdef"[(value >> shift) & 0xf];
        }
    }
};

} // namespace

Result HangKey::start(const Handle* filesystem_root, const Handle* service_manager) {
    if (started_) return 0;
    filesystem_root_ = filesystem_root;
    service_manager_ = service_manager;
    Result rc = threadCreate(&thread_, entry, this, nullptr, StackSize, Priority, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&thread_);
        if (R_FAILED(rc)) threadClose(&thread_);
    }
    started_ = R_SUCCEEDED(rc);
    return rc;
}

void HangKey::entry(void* self) {
    static_cast<HangKey*>(self)->run();
}

void HangKey::run() {
    u32 held = 0;
    for (;;) {
        svcSleepThread(CheckNs);
        if ((heldButtons() & Combo) != Combo) {
            held = 0;
            continue;
        }
        if (++held == HeldChecks) fire();
    }
}

Result HangKey::terminate(u64 process_id) {
    const Handle master = *service_manager_;
    if (master == INVALID_HANDLE) return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    Service sm;
    serviceCreate(&sm, master);
    sm.own_handle = false;
    Handle pgl = INVALID_HANDLE;
    const u64 name = serviceName("pgl");
    Result rc = serviceDispatchIn(&sm, 1, name,
        .out_handle_attrs = { SfOutHandleAttr_HipcMove },
        .out_handles = &pgl,
    ); // GetServiceHandle
    if (R_FAILED(rc)) return rc;
    TipcService service;
    tipcCreate(&service, pgl);
    rc = tipcDispatchIn(&service, 1, process_id); // TerminateProcess
    tipcClose(&service);
    return rc;
}

void HangKey::fire() {
    Text text;
    text.add("hang key at tick ");
    text.hex(armGetSystemTick(), 16);
    text.add("\n");
    u64 process_id = 0;
    Result rc = pmdmntGetApplicationProcessId(&process_id);
    text.add("application process ");
    text.hex(process_id, 16);
    text.add(" (pm:dmnt ");
    text.hex(rc, 8);
    text.add(")\n");
    if (R_SUCCEEDED(rc) && process_id) {
        u64 program_id = 0;
        text.add("program ");
        text.hex(R_SUCCEEDED(pmdmntGetProgramId(&program_id, process_id)) ? program_id : 0, 16);
        text.add("\n");
        rc = terminate(process_id);
        text.add("pgl TerminateProcess: ");
        text.hex(rc, 8);
        text.add("\n");
    } else {
        text.add("no application to end\n");
    }
    record(text.bytes, text.size);
}

void HangKey::record(const char* text, size_t size) {
    const Handle root = *filesystem_root_;
    if (root == INVALID_HANDLE) return;
    SdWriter writer;
    if (R_SUCCEEDED(writer.begin(root, RecordPath, size)) &&
        R_SUCCEEDED(writer.write(text, size))) {
        writer.finish();
    }
}
