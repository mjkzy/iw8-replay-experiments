#include "alwaysloaded_wait.h"
#include <windows.h>
#include <atomic>
#include <cstring>
#include "logger.h"
#include "replay_bindings.h"
#include "safemem.h"

namespace alwaysloadedwait {
namespace {
using Update = void (*)();
using Check = bool (*)();
std::atomic<Update> g_update{nullptr};
std::atomic<Check> g_timedOut{nullptr};
Check g_isLoading = nullptr;
std::atomic<ULONGLONG> g_lastUpdate{0};
std::atomic<ULONGLONG> g_lastCheck{0};
std::atomic<ULONGLONG> g_waitStart{0};
std::atomic<unsigned> g_reports{0};

void ObserveUpdate() {
    g_lastUpdate.store(GetTickCount64(), std::memory_order_release);
    g_update.load(std::memory_order_acquire)();
}

bool TimedOut() {
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastCheck.exchange(now, std::memory_order_acq_rel) > 100)
        g_waitStart.store(now, std::memory_order_release);
    if (g_timedOut.load(std::memory_order_acquire)())
        return true;
    if (g_isLoading())
        return false;
    const ULONGLONG waitStart = g_waitStart.load(std::memory_order_acquire);
    const ULONGLONG lastUpdate = g_lastUpdate.load(std::memory_order_acquire);
    const ULONGLONG idleSince = lastUpdate > waitStart ? lastUpdate : waitStart;
    if (now - idleSince < 500)
        return false;
    if (g_reports.fetch_add(1, std::memory_order_relaxed) < 16)
        LOG_INFO("Fastfile",
                 "alwaysloaded wait ended after %llu ms: no screen update for %llu ms",
                 now - waitStart, now - idleSince);
    return true;
}
}

hook::Status Install(uintptr_t imageBase) {
    const auto& loading = replay::AlwaysLoadedIsLoading;
    uint8_t bytes[sizeof(loading.bytes)]{};
    if (!safemem::ReadBytes(reinterpret_cast<void*>(imageBase + loading.rva), bytes, loading.size) ||
        memcmp(bytes, loading.bytes, loading.size))
        return hook::Status::Failed;
    g_isLoading = reinterpret_cast<Check>(imageBase + loading.rva);
    auto status = hook::Install(reinterpret_cast<void*>(imageBase + replay::AlwaysLoadedUpdate.rva),
                                &ObserveUpdate, replay::AlwaysLoadedUpdate.bytes,
                                replay::AlwaysLoadedUpdate.size, g_update);
    if (status != hook::Status::Installed)
        return status;
    return hook::Install(reinterpret_cast<void*>(imageBase + replay::AlwaysLoadedTimedOut.rva),
                         &TimedOut, replay::AlwaysLoadedTimedOut.bytes,
                         replay::AlwaysLoadedTimedOut.size, g_timedOut);
}
}
