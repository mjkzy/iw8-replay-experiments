#pragma once
#include <windows.h>
#include <string>
#include "str_obf.h" // OBFW() — obfuscate the ini section/keys so they don't enumerate features

// Optional settings next to the proxy. The default profile enables offline MP.
namespace config {
struct Settings {
    bool console = true;      // attach/create the shared console
    bool hookBool = true;     // override the offline bool-dvar set (Dvar_RegisterBool)
    bool hookVariant = false; // trace every dvar (Dvar_RegisterVariant) -> mw120rproxy.trace.log
    bool offlineAuth = true;  // consistent local controller identity and offline auth state
    bool fastfileDiagnostics = true;    // observe native DB open results without redirecting them
    bool engineDiagnostics = true;      // native debug output and error call chains
    bool developerUI = true;            // native in-game console and F6 package browser
    bool customMapLoader = true;        // selected-package reads through native disk handles
    bool customMapFileMonitor = false;  // trace selected zone file-open requests
    bool customMapFileRedirect = false; // replace an observed selected zone path
    bool loadPrefetch = true;           // record game-folder reads, read them ahead on the next run
    bool frontendScene = false;         // 3D menu scene and its mp_frontend zone
    int maxAgents = 24;                 // agent count floor for spawnagent; 0 = native dvars only
    int customScriptsKb = 256;          // script pool reserve for custom_scripts GSC; 0 = off
    int assetPoolScale = 2;            // small XAsset pool multiplier (vfx, animpkg, weapon...); 1 = native
    bool renderdoc = false;             // load renderdoc.dll at startup (also -renderdoc)
    std::wstring renderdocPath;         // renderdoc.dll or its folder; empty = registry/Program Files
    std::string hookTrigger = "loadimage"; // "loadimage" (default) | "prologue"
};

inline Settings Load(HMODULE self) {
    Settings s;
    wchar_t path[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(self, path, MAX_PATH);
    if (!len || len >= MAX_PATH)
        return s;
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash)
        return s;
    slash[1] = 0;
    wchar_t ini[MAX_PATH];
    if (_snwprintf_s(ini, _countof(ini), _TRUNCATE, OBFW(L"%smw120rproxy.ini"), path) <= 0)
        return s;

    // OBFW-wrapped section + keys: the ini section, every key, and the string defaults are stored
    // encrypted, so a `strings`/IDA pass over .rdata no longer enumerates the feature set.
    auto geti = [&](const wchar_t* key, int def) {
        return GetPrivateProfileIntW(OBFW(L"mw120rproxy"), key, def, ini);
    };
    s.console = geti(OBFW(L"console"), s.console) != 0;
    s.hookBool = geti(OBFW(L"hook_bool"), s.hookBool) != 0;
    s.hookVariant = geti(OBFW(L"hook_variant"), s.hookVariant) != 0;
    s.offlineAuth = geti(OBFW(L"offline_auth"), s.offlineAuth) != 0;
    s.fastfileDiagnostics = geti(OBFW(L"fastfile_diagnostics"), s.fastfileDiagnostics) != 0;
    s.engineDiagnostics = geti(OBFW(L"engine_diagnostics"), s.engineDiagnostics) != 0;
    s.developerUI = geti(OBFW(L"developer_ui"), s.developerUI) != 0;
    s.customMapLoader = geti(OBFW(L"custom_map_loader"), s.customMapLoader) != 0;
    s.customMapFileMonitor = geti(OBFW(L"custom_map_file_monitor"), s.customMapFileMonitor) != 0;
    s.customMapFileRedirect = geti(OBFW(L"custom_map_file_redirect"), s.customMapFileRedirect) != 0;
    s.loadPrefetch = geti(OBFW(L"load_prefetch"), s.loadPrefetch) != 0;
    s.frontendScene = geti(OBFW(L"frontend_scene"), s.frontendScene) != 0;
    s.maxAgents = geti(OBFW(L"max_agents"), s.maxAgents);
    s.customScriptsKb = geti(OBFW(L"custom_scripts_reserve_kb"), s.customScriptsKb);
    s.assetPoolScale = geti(OBFW(L"asset_pool_scale"), s.assetPoolScale);
    s.renderdoc = geti(OBFW(L"renderdoc"), s.renderdoc) != 0;
    wchar_t renderdocPath[MAX_PATH]{};
    GetPrivateProfileStringW(OBFW(L"mw120rproxy"), OBFW(L"renderdoc_path"), L"", renderdocPath,
                             _countof(renderdocPath), ini);
    s.renderdocPath = renderdocPath;
    if (s.customMapFileRedirect)
        s.customMapFileMonitor = true;

    wchar_t trig[64]{};
    GetPrivateProfileStringW(OBFW(L"mw120rproxy"), OBFW(L"hook_trigger"), OBFW(L"loadimage"), trig,
                             _countof(trig), ini);
    char trigA[64]{};
    WideCharToMultiByte(CP_ACP, 0, trig, -1, trigA, sizeof(trigA), nullptr, nullptr);
    s.hookTrigger = trigA;

    return s;
}
}
