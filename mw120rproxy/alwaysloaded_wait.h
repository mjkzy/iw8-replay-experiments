#pragma once
#include <cstdint>
#include "inline_hook.h"

// The database thread waits for the alwaysloaded streamer after each zone load.
// The streamer state advances only in Stream_AlwaysLoaded_Update, which runs once
// per screen update. While the main thread blocks and no screen update runs, the
// wait can only end by its 3 s no-progress timeout. This ends the wait after
// 500 ms without a screen update, through the same native timeout path.
namespace alwaysloadedwait {
hook::Status Install(uintptr_t imageBase);
}
