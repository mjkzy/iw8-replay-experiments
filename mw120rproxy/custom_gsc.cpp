#include "custom_gsc.h"
#include <windows.h>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include <xsk/gsc/engine/iw8.hpp>
#include "logger.h"
#include "replay_bindings.h"
#include "safemem.h"

namespace customgsc {
namespace {
using LevelLoadScripts = uintptr_t (*)(void* level, uintptr_t, uintptr_t, uintptr_t);
using BeginLoadScripts = void (*)(void* ctx, uint8_t, uint32_t);
using EndLoadScripts = void (*)(void* ctx);
using LoadScriptFile = void (*)(void* ctx, const char* name);
using LoadLevel = void (*)();
using AllocZoneMemory = void (*)(uint64_t* blockSize, const char* zone, void* zoneMem,
                                 XBlock* blocks);

using ScriptContextServer = void* (*)();
using LoadScript = uint32_t (*)(void* ctx, const char* name);
using GetFunctionHandle = uint32_t (*)(void* ctx, const char* name, uint32_t token);
using ExecThread = uint32_t (*)(void* ctx, uint32_t handle, uint32_t paramCount);
using FreeThread = void (*)(void* ctx, uint32_t thread);
using ProcessScript = void (*)(void* ctx, const ScriptFile* script);
using AssetExists = bool (*)(int type, const char* name);
using FindAsset = void* (*)(int type, const char* name, int allowDefault);
using GetRawBuffer = void (*)(const RawFile* file, char* buffer, int size);

constexpr int kScriptFileType = 0x34;
constexpr size_t kScriptBlock = 6;

std::atomic<LevelLoadScripts> g_levelLoad{nullptr};
std::atomic<BeginLoadScripts> g_begin{nullptr};
std::atomic<EndLoadScripts> g_end{nullptr};
std::atomic<LoadScriptFile> g_loadFile{nullptr};
std::atomic<LoadLevel> g_loadLevel{nullptr};
std::atomic<AllocZoneMemory> g_alloc{nullptr};

ScriptContextServer g_serverContext = nullptr;
LoadScript g_loadScript = nullptr;
GetFunctionHandle g_getHandle = nullptr;
ExecThread g_exec = nullptr;
FreeThread g_free = nullptr;
ProcessScript g_process = nullptr;
AssetExists g_assetExists = nullptr;
FindAsset g_findAsset = nullptr;
GetRawBuffer g_getRawBuffer = nullptr;

struct Source {
    std::filesystem::path path;
    bool autorun = false;
};

struct Handles {
    std::string name;
    uint32_t main = 0;
    uint32_t init = 0;
};

std::filesystem::path g_root;
std::mutex g_logLock;
FILE* g_log = nullptr;
size_t g_reserveSize = 0;
std::atomic<uint8_t*> g_reserve{nullptr};
size_t g_reserveUsed = 0;

bool g_inLevelLoad = false;
std::string g_map;
std::unordered_map<std::string, Source> g_sources;
std::vector<std::string> g_autorun;
std::vector<Handles> g_handles;
std::vector<std::vector<uint8_t>> g_stacks;
std::unique_ptr<xsk::gsc::iw8::context> g_compiler;

void Logf(const char* fmt, ...) {
    char body[2048];
    va_list args;
    va_start(args, fmt);
    vsnprintf(body, sizeof(body), fmt, args);
    va_end(args);
    LOG_INFO("GSC", "%s", body);
    std::lock_guard<std::mutex> lock(g_logLock);
    if (!g_log)
        return;
    SYSTEMTIME time{};
    GetLocalTime(&time);
    fprintf(g_log, "[%02u:%02u:%02u.%03u] %s\n", time.wHour, time.wMinute, time.wSecond,
            time.wMilliseconds, body);
    fflush(g_log);
}

void LogBlock(const char* title, const std::string& text) {
    Logf("%s", title);
    size_t start = 0;
    while (start < text.size()) {
        auto end = text.find('\n', start);
        if (end == std::string::npos)
            end = text.size();
        Logf("    %s", text.substr(start, end - start).c_str());
        start = end + 1;
    }
}

std::string NormalizeName(std::string name) {
    for (auto& c : name) {
        if (c == '\\')
            c = '/';
        else if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return name;
}

bool ReadFile(const std::filesystem::path& path, std::vector<uint8_t>& data) {
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    data.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return true;
}

std::vector<uint8_t> ZlibStored(const uint8_t* data, size_t size) {
    std::vector<uint8_t> out{0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < size; ++i) {
        a = (a + data[i]) % 65521;
        b = (b + a) % 65521;
    }
    size_t offset = 0;
    do {
        const auto chunk = static_cast<uint16_t>(size - offset > 0xFFFF ? 0xFFFF : size - offset);
        const bool last = offset + chunk == size;
        out.push_back(last ? 1 : 0);
        out.push_back(static_cast<uint8_t>(chunk));
        out.push_back(static_cast<uint8_t>(chunk >> 8));
        out.push_back(static_cast<uint8_t>(~chunk));
        out.push_back(static_cast<uint8_t>(~chunk >> 8));
        out.insert(out.end(), data + offset, data + offset + chunk);
        offset += chunk;
    } while (offset < size);
    const uint32_t adler = (b << 16) | a;
    for (int shift = 24; shift >= 0; shift -= 8)
        out.push_back(static_cast<uint8_t>(adler >> shift));
    return out;
}

void AddSources(const std::filesystem::path& folder, const std::string& prefix) {
    std::error_code error;
    if (!std::filesystem::is_directory(folder, error))
        return;
    for (const auto& entry : std::filesystem::directory_iterator(folder, error)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".gsc")
            continue;
        const auto name = NormalizeName(prefix + entry.path().filename().string());
        g_sources[name] = {entry.path(), true};
        g_autorun.push_back(name);
    }
}

void AddOverrides() {
    std::error_code error;
    const auto folder = g_root / "scripts";
    if (!std::filesystem::is_directory(folder, error))
        return;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder, error)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".gsc")
            continue;
        const auto relative = std::filesystem::relative(entry.path(), g_root, error);
        g_sources[NormalizeName(relative.generic_string())] = {entry.path(), false};
    }
}

void ScanSources() {
    g_sources.clear();
    g_autorun.clear();
    AddSources(g_root, "custom_scripts/");
    if (!g_map.empty())
        AddSources(g_root / g_map, "custom_scripts/" + g_map + "/");
    AddOverrides();
}

std::pair<xsk::gsc::buffer, std::vector<uint8_t>> ReadStockScript(const std::string& name) {
    std::string lookup = name;
    if (!g_assetExists(kScriptFileType, lookup.c_str())) {
        auto stem = name;
        if (stem.ends_with(".gsc"))
            stem.resize(stem.size() - 4);
        lookup = std::to_string(g_compiler->token_id(stem));
        if (!g_assetExists(kScriptFileType, lookup.c_str()))
            throw std::runtime_error(std::format("could not find include '{}'", name));
    }
    const auto* script =
        static_cast<const ScriptFile*>(g_findAsset(kScriptFileType, lookup.c_str(), 0));
    if (!script || !script->bytecode || script->len <= 0)
        throw std::runtime_error(std::format("could not read include '{}'", name));

    std::vector<uint8_t> stack(static_cast<size_t>(script->len) + 1);
    const RawFile raw{script->name, script->compressedLen, script->len, script->buffer};
    g_getRawBuffer(&raw, reinterpret_cast<char*>(stack.data()), static_cast<int>(stack.size()));
    stack.resize(static_cast<size_t>(script->len));
    return {{script->bytecode, static_cast<size_t>(script->bytecodeLen)}, std::move(stack)};
}

std::pair<xsk::gsc::buffer, std::vector<uint8_t>> ReadInclude(const xsk::gsc::context*,
                                                              const std::string& name) {
    std::vector<uint8_t> data;
    if (ReadFile(g_root / name, data) && !data.empty())
        return {{}, std::move(data)};
    return ReadStockScript(name);
}

void InitCompiler() {
    if (!g_compiler)
        g_compiler = std::make_unique<xsk::gsc::iw8::context>(xsk::gsc::instance::server);
    g_compiler->init(xsk::gsc::build::prod, ReadInclude);
}

bool InScriptPool(void* ctx, const uint8_t* data, size_t size) {
    const auto base = *reinterpret_cast<uintptr_t*>(static_cast<uint8_t*>(ctx) + 0x3548);
    const auto poolSize = *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(ctx) + 0xC6C);
    const auto start = reinterpret_cast<uintptr_t>(data);
    return start >= base && start + size <= base + poolSize;
}

bool CompileAndProcess(void* ctx, const char* name, const Source& source) {
    std::vector<uint8_t> text;
    if (!ReadFile(source.path, text)) {
        Logf("ERROR %s: could not read %s", name, source.path.string().c_str());
        return false;
    }
    uint8_t* reserve = g_reserve.load(std::memory_order_acquire);
    if (!reserve) {
        Logf("ERROR %s: no script pool reserve (code_post_gfx was not seen)", name);
        return false;
    }
    try {
        const auto assembly = g_compiler->compiler().compile(name, text);
        const auto [bytecode, stack, devmap] = g_compiler->assembler().assemble(*assembly);

        const size_t offset = (g_reserveUsed + 0xF) & ~size_t(0xF);
        if (offset + bytecode.size > g_reserveSize) {
            Logf("ERROR %s: bytecode 0x%zX does not fit, reserve 0x%zX used 0x%zX", name,
                 bytecode.size, g_reserveSize, g_reserveUsed);
            return false;
        }
        if (!InScriptPool(ctx, reserve + offset, bytecode.size)) {
            Logf("ERROR %s: reserve %p is outside the script pool", name, reserve);
            return false;
        }
        std::memcpy(reserve + offset, bytecode.data, bytecode.size);
        g_reserveUsed = offset + bytecode.size;
        g_stacks.push_back(ZlibStored(stack.data, stack.size));

        const ScriptFile file{name,
                              static_cast<int32_t>(g_stacks.back().size()),
                              static_cast<int32_t>(stack.size),
                              static_cast<int32_t>(bytecode.size),
                              0,
                              g_stacks.back().data(),
                              reserve + offset};
        g_process(ctx, &file);
        Logf("compiled %s: %zu functions, bytecode 0x%zX, stack 0x%zX", name,
             assembly->functions.size(), bytecode.size, stack.size);
        return true;
    } catch (const std::exception& e) {
        LogBlock(std::format("ERROR {}: compile failed", name).c_str(), e.what());
        return false;
    }
}

void LoadScriptFileDetour(void* ctx, const char* name) {
    const auto original = g_loadFile.load(std::memory_order_acquire);
    if (!g_inLevelLoad || !name || ctx != g_serverContext())
        return original(ctx, name);
    const auto source = g_sources.find(NormalizeName(name));
    if (source == g_sources.end())
        return original(ctx, name);
    if (CompileAndProcess(ctx, name, source->second))
        return;
    if (!source->second.autorun) {
        Logf("%s: override failed, the stock script loads", name);
        original(ctx, name);
    }
}

void LoadCustomScripts(void* ctx) {
    for (const auto& name : g_autorun) {
        g_loadScript(ctx, name.c_str());
        Handles handles{name, g_getHandle(ctx, name.c_str(), g_compiler->token_id("main")),
                        g_getHandle(ctx, name.c_str(), g_compiler->token_id("init"))};
        Logf("%s: main=%s init=%s", name.c_str(), handles.main ? "yes" : "no",
             handles.init ? "yes" : "no");
        if (handles.main || handles.init)
            g_handles.push_back(std::move(handles));
    }
}

uintptr_t LevelLoadDetour(void* level, uintptr_t a, uintptr_t b, uintptr_t c) {
    char map[64]{};
    safemem::ReadString(static_cast<const char*>(level), map, sizeof(map));
    g_map = NormalizeName(map);
    g_handles.clear();
    g_stacks.clear();
    g_reserveUsed = 0;
    g_inLevelLoad = !g_map.empty() && g_map.find("frontend") == std::string::npos;
    if (g_inLevelLoad) {
        ScanSources();
        InitCompiler();
        Logf("level %s: %zu scripts to run, %zu files in %s", g_map.c_str(), g_autorun.size(),
             g_sources.size(), g_root.string().c_str());
    }
    const auto result = g_levelLoad.load(std::memory_order_acquire)(level, a, b, c);
    g_inLevelLoad = false;
    return result;
}

void BeginLoadScriptsDetour(void* ctx, uint8_t a, uint32_t b) {
    g_begin.load(std::memory_order_acquire)(ctx, a, b);
    if (g_inLevelLoad && ctx == g_serverContext())
        LoadCustomScripts(ctx);
}

void EndLoadScriptsDetour(void* ctx) {
    g_end.load(std::memory_order_acquire)(ctx);
    if (g_inLevelLoad && ctx == g_serverContext() && g_compiler) {
        g_compiler->cleanup();
        Logf("level %s: scripts loaded, reserve used 0x%zX of 0x%zX", g_map.c_str(),
             g_reserveUsed, g_reserveSize);
    }
}

void RunHandles(bool main) {
    void* ctx = g_serverContext();
    for (const auto& handles : g_handles) {
        const auto handle = main ? handles.main : handles.init;
        if (!handle)
            continue;
        Logf("run %s::%s", handles.name.c_str(), main ? "main" : "init");
        g_free(ctx, g_exec(ctx, handle, 0));
    }
}

void LoadLevelDetour() {
    RunHandles(true);
    g_loadLevel.load(std::memory_order_acquire)();
    RunHandles(false);
}

void AllocZoneMemoryDetour(uint64_t* blockSize, const char* zone, void* zoneMem, XBlock* blocks) {
    const auto original = g_alloc.load(std::memory_order_acquire);
    if (g_reserve.load(std::memory_order_acquire) || !zone || _stricmp(zone, "code_post_gfx") != 0)
        return original(blockSize, zone, zoneMem, blocks);
    const auto used = (blockSize[kScriptBlock] + 0xF) & ~uint64_t(0xF);
    blockSize[kScriptBlock] = used + g_reserveSize;
    original(blockSize, zone, zoneMem, blocks);
    if (!blocks[kScriptBlock].data) {
        Logf("ERROR code_post_gfx has no script block; custom scripts are disabled");
        return;
    }
    g_reserve.store(blocks[kScriptBlock].data + used, std::memory_order_release);
    Logf("script pool reserve 0x%zX at %p (code_post_gfx block 6 + 0x%llX)", g_reserveSize,
         blocks[kScriptBlock].data + used, static_cast<unsigned long long>(used));
}

bool Matches(uintptr_t base, const replay::Binding& binding) {
    uint8_t bytes[64]{};
    return safemem::ReadBytes(reinterpret_cast<const void*>(base + binding.rva), bytes,
                              binding.size) &&
           std::memcmp(bytes, binding.bytes, binding.size) == 0;
}

template <typename Fn>
bool Bind(uintptr_t base, const replay::Binding& binding, Fn& fn) {
    if (!Matches(base, binding))
        return false;
    fn = reinterpret_cast<Fn>(base + binding.rva);
    return true;
}

template <typename Fn>
hook::Status Hook(uintptr_t base, const replay::Binding& binding, Fn detour,
                  std::atomic<Fn>& original) {
    return hook::Install(reinterpret_cast<void*>(base + binding.rva), detour, binding.bytes,
                         binding.size, original);
}
}

hook::Status Install(uintptr_t base, int reserveKb) {
    if (reserveKb <= 0)
        return hook::Status::Installed;
    if (g_loadLevel.load(std::memory_order_acquire))
        return hook::Status::Installed;

    if (!Bind(base, replay::ScriptContextServer, g_serverContext) ||
        !Bind(base, replay::ScrLoadScript, g_loadScript) ||
        !Bind(base, replay::ScrGetFunctionHandle, g_getHandle) ||
        !Bind(base, replay::ScrExecThread, g_exec) || !Bind(base, replay::ScrFreeThread, g_free) ||
        !Bind(base, replay::ProcessScriptFile, g_process) ||
        !Bind(base, replay::DBXAssetExists, g_assetExists) ||
        !Bind(base, replay::FindAsset, g_findAsset) ||
        !Bind(base, replay::DBGetRawBuffer, g_getRawBuffer))
        return hook::Status::NotReady;

    wchar_t executable[32768]{};
    const DWORD length =
        GetModuleFileNameW(nullptr, executable, static_cast<DWORD>(std::size(executable)));
    if (!length || length >= std::size(executable))
        return hook::Status::Failed;
    const auto folder = std::filesystem::path(executable).parent_path();
    g_root = folder / "mods" / "mw120r" / "custom_scripts";
    std::error_code error;
    std::filesystem::create_directories(g_root, error);
    g_log = _wfsopen((folder / "mw120rproxy.gsc.log").c_str(), L"w", _SH_DENYWR);
    g_reserveSize = static_cast<size_t>(reserveKb) * 1024;

    auto status = Hook(base, replay::DBAllocXZoneMemoryInternal, &AllocZoneMemoryDetour, g_alloc);
    if (status == hook::Status::Installed)
        status = Hook(base, replay::LevelLoadScripts, &LevelLoadDetour, g_levelLoad);
    if (status == hook::Status::Installed)
        status = Hook(base, replay::ScrBeginLoadScripts, &BeginLoadScriptsDetour, g_begin);
    if (status == hook::Status::Installed)
        status = Hook(base, replay::ScrEndLoadScripts, &EndLoadScriptsDetour, g_end);
    if (status == hook::Status::Installed)
        status = Hook(base, replay::ProcessScriptFileCall, &LoadScriptFileDetour, g_loadFile);
    if (status == hook::Status::Installed)
        status = Hook(base, replay::GScrLoadLevel, &LoadLevelDetour, g_loadLevel);
    if (status == hook::Status::Installed)
        Logf("custom GSC loader ready: %s, reserve %d KB", g_root.string().c_str(), reserveKb);
    return status;
}
}
