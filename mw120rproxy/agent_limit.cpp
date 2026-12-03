#include "agent_limit.h"
#include <atomic>
#include <cstring>
#include "logger.h"
#include "replay_bindings.h"
#include "safemem.h"

namespace agentlimit {
namespace {
using SetupAgentCount = uint8_t (*)(const char* gametype);
using GameStateInfoGet = uint8_t* (*)();
std::atomic<SetupAgentCount> g_setup{nullptr};
GameStateInfoGet g_gameStateInfo = nullptr;
uint8_t g_maxAgents = 0;

uint8_t SetupAgentCountDetour(const char* gametype) {
    const uint8_t native = g_setup.load(std::memory_order_acquire)(gametype);
    if (native >= g_maxAgents)
        return native;
    g_gameStateInfo()[0x44EA] = g_maxAgents; // GameStateInfo::agentMaxCount
    LOG_INFO("Agents", "gametype %s: agent count %u -> %u", gametype ? gametype : "?",
             unsigned(native), unsigned(g_maxAgents));
    return g_maxAgents;
}
}

hook::Status Install(uintptr_t imageBase, int maxAgents) {
    if (maxAgents <= 0)
        return hook::Status::Installed;
    g_maxAgents = static_cast<uint8_t>(maxAgents > 48 ? 48 : maxAgents);

    const auto call = imageBase + replay::AgentSetupGameStateCall.rva;
    uint8_t opcode = 0;
    int32_t rel = 0;
    if (!safemem::ReadBytes(reinterpret_cast<const void*>(call), &opcode, 1) ||
        !safemem::ReadBytes(reinterpret_cast<const void*>(call + 1), &rel, 4))
        return hook::Status::NotReady;
    if (opcode != 0xE8)
        return hook::Status::NotReady;
    g_gameStateInfo = reinterpret_cast<GameStateInfoGet>(call + 5 + rel);

    return hook::Install(reinterpret_cast<void*>(imageBase + replay::AgentSetupAgentCount.rva),
                         &SetupAgentCountDetour, replay::AgentSetupAgentCount.bytes,
                         replay::AgentSetupAgentCount.size, g_setup);
}
}
