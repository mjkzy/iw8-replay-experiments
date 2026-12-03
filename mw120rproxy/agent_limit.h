#pragma once
#include <cstdint>
#include "inline_hook.h"

// SV_AgentSetupAgentCount reads scr_<gametype>_maxagents, then scr_default_maxagents.
// No stock gametype registers either dvar, so the agent count is 0 and spawnagent fails.
// This raises the count to max_agents (clamped to the native 48) when the dvars give less.
namespace agentlimit {
hook::Status Install(uintptr_t imageBase, int maxAgents);
}
