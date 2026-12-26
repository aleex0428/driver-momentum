// SPDX-License-Identifier: MIT
// The in-game test's "seen" line (tools/humo.py in the author's workspace): the render thread marks a real draw of the
// Form Guide, the game thread logs "[driver-momentum] drawn: ..." once per session. A new session waits for its own
// draw.
#pragma once

#include <atomic>

namespace driver_form {

struct SeenLine {
    std::atomic<bool> drawn{false};
    bool logged = false; // the game thread's own

    void mark() { drawn.store(true, std::memory_order_relaxed); }
    void reset()
    {
        drawn.store(false, std::memory_order_relaxed);
        logged = false;
    }
    // true once per session, after a draw: the caller logs the line
    bool take()
    {
        if (logged || !drawn.load(std::memory_order_relaxed))
            return false;
        logged = true;
        return true;
    }
};

} // namespace driver_form
