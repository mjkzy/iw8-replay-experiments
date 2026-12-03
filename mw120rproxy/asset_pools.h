#pragma once
#include <cstdint>
#include "inline_hook.h"

// Multiplies the size of the small XAsset pools after DB pool init. Each pool keeps its native
// entries; the new entries go to the front of the free list.
namespace assetpools {
hook::Status Install(uintptr_t imageBase, int scale);
}
