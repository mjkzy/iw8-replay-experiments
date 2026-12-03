#include "custom_transients.h"

#include "custom_maps.h"
#include "game.h"
#include "logger.h"

#include <atomic>

namespace {
using SetCollisionTransientMode_t = void(__fastcall*)(int mode);
std::atomic<SetCollisionTransientMode_t> g_original{nullptr};

// Mode 1 streams only the tiles near the local host; mode 2 sets up every tile of the map.
void __fastcall SetCollisionTransientMode(int mode) {
    if (mode == 1 && custommaps::SelectedHasTransients()) {
        LOG_INFO("Transients", "collision tiles: all tiles instead of tiles near the host");
        mode = 2;
    }
    g_original.load(std::memory_order_acquire)(mode);
}
}

namespace customtransients {
hook::Status Install(uintptr_t base) {
    auto* target = reinterpret_cast<void*>(base + game::kSetCollisionTransientModeRVA);
    const auto status = hook::Install(target, &SetCollisionTransientMode,
                                      game::kSetCollisionTransientModePrologue,
                                      sizeof(game::kSetCollisionTransientModePrologue), g_original);
    if (status == hook::Status::Installed)
        LOG_INFO("Transients", "collision transient mode hook installed at RVA 0x%llX",
                 (unsigned long long)game::kSetCollisionTransientModeRVA);
    return status;
}
}
