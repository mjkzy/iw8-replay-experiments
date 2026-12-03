#include "asset_pools.h"
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstring>
#include "logger.h"
#include "replay_bindings.h"
#include "safemem.h"

namespace assetpools {
namespace {
struct XAssetPool {
    uint8_t* entries;
    void* freeHead;
    uint32_t poolSize;
    uint32_t itemSize;
};
static_assert(sizeof(XAssetPool) == 0x18);

enum AssetType {
    ASSET_TYPE_LIGHT_DEF = 34,
    ASSET_TYPE_WEAPON = 43,
    ASSET_TYPE_VFX = 44,
    ASSET_TYPE_IMPACT_FX = 45,
    ASSET_TYPE_TRACER = 58,
    ASSET_TYPE_NET_CONST_STRINGS = 61,
    ASSET_TYPE_SCRIPTABLE = 63,
    ASSET_TYPE_ANIM_PACKAGE = 77,
    ASSET_TYPE_SFX_PACKAGE = 78,
};

// Pools with no direct reference to their entries or header outside the generic alloc and free.
constexpr AssetType kGrowablePools[] = {
    ASSET_TYPE_LIGHT_DEF,  ASSET_TYPE_WEAPON,       ASSET_TYPE_VFX,
    ASSET_TYPE_IMPACT_FX,  ASSET_TYPE_TRACER,       ASSET_TYPE_NET_CONST_STRINGS,
    ASSET_TYPE_SCRIPTABLE, ASSET_TYPE_ANIM_PACKAGE, ASSET_TYPE_SFX_PACKAGE,
};

using PoolInitFn = void (*)();
std::atomic<PoolInitFn> g_poolInit{nullptr};
XAssetPool* g_pools = nullptr;
uint32_t g_scale = 1;

XAssetPool* PoolTable(uintptr_t imageBase) {
    const auto alloc = imageBase + replay::PoolAlloc.rva;
    uint8_t bytes[64]{};
    if (!safemem::ReadBytes(reinterpret_cast<const void*>(alloc), bytes, replay::PoolAlloc.size + 4) ||
        memcmp(bytes, replay::PoolAlloc.bytes, replay::PoolAlloc.size) != 0)
        return nullptr;
    int32_t rel = 0;
    std::memcpy(&rel, bytes + 10, sizeof(rel)); // lea rax, freeHead table
    const auto freeHeads = alloc + 14 + rel;
    return reinterpret_cast<XAssetPool*>(freeHeads - offsetof(XAssetPool, freeHead));
}

void Grow(XAssetPool& pool, int type, uint32_t size) {
    if (size <= pool.poolSize)
        return;
    const uint32_t extra = size - pool.poolSize;
    auto* block = static_cast<uint8_t*>(VirtualAlloc(nullptr, size_t(extra) * pool.itemSize,
                                                     MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!block) {
        LOG_ERR("Pools", "type %d: no memory for %u entries", type, extra);
        return;
    }
    for (uint32_t i = 0; i + 1 < extra; ++i)
        *reinterpret_cast<void**>(block + size_t(i) * pool.itemSize) =
            block + size_t(i + 1) * pool.itemSize;
    *reinterpret_cast<void**>(block + size_t(extra - 1) * pool.itemSize) = pool.freeHead;
    pool.freeHead = block;
    LOG_INFO("Pools", "type %d: %u -> %u entries (%u bytes each)", type, pool.poolSize, size,
             pool.itemSize);
}

void GrowPools() {
    for (const auto type : kGrowablePools)
        Grow(g_pools[type], type, g_pools[type].poolSize * g_scale);
}

void PoolInitDetour() {
    g_poolInit.load(std::memory_order_acquire)();
    GrowPools();
}
}

hook::Status Install(uintptr_t imageBase, int scale) {
    if (g_pools || scale <= 1)
        return hook::Status::Installed;
    auto* pools = PoolTable(imageBase);
    if (!pools)
        return hook::Status::NotReady;
    g_pools = pools;
    g_scale = static_cast<uint32_t>(scale);
    if (g_pools[ASSET_TYPE_ANIM_PACKAGE].entries) {
        GrowPools();
        return hook::Status::Installed;
    }
    return hook::Install(reinterpret_cast<void*>(imageBase + replay::PoolInit.rva), &PoolInitDetour,
                         replay::PoolInit.bytes, replay::PoolInit.size, g_poolInit);
}
}
