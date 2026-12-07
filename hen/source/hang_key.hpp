// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <switch.h>

/// The hang key: L, R, ZL, ZR and Plus held for 3 seconds on any controller
/// ends the running application through pgl's TerminateProcess, as creport
/// does after a crash, and writes what it did to sdmc:/kaihen/hang/hen.txt.
///
/// It is for a game that hangs past HOME. It runs on a thread of its own, so
/// a stalled HEN loop does not stop it, and reads controllers the way game
/// arming does (HidNpadSystemExtState), so it starts once game arming has set
/// up input. It ends the game without a crash report: a game that can still
/// run its own threads is better crashed from inside (Hang Report's
/// L+R+ZL+ZR+Minus), so that creport records them.
class HangKey {
  public:
    /// `filesystem_root` and `service_manager` are HEN's own handles, read
    /// each time the key fires: FS's SM session reaches pgl, which HEN's own
    /// sm: session does not.
    Result start(const Handle* filesystem_root, const Handle* service_manager);

  private:
    static void entry(void* self);
    void run();
    void fire();
    Result terminate(u64 process_id);
    void record(const char* text, size_t size);

    Thread thread_ = {};
    bool started_ = false;
    const Handle* filesystem_root_ = nullptr;
    const Handle* service_manager_ = nullptr;
};
