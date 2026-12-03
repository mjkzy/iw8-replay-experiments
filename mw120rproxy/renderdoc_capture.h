#pragma once
#include <windows.h>
#include <string>

// Loads renderdoc.dll before the game creates its D3D12 device, so the RenderDoc
// capture keys (F12 / PrintScreen) work. Enabled by -renderdoc or renderdoc=1.
namespace renderdoccapture {
bool Requested(bool configEnabled);
void Load(const std::wstring& configuredPath);
}
