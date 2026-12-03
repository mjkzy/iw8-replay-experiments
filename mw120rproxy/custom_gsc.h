#pragma once
#include <cstdint>
#include "inline_hook.h"

// Runtime GSC loader for <exe>\mods\mw120r\custom_scripts.
//   custom_scripts\*.gsc            compiled and run on each map load
//   custom_scripts\<map>\*.gsc      compiled and run on <map> only
//   custom_scripts\scripts\...      replaces the stock script with the same name
// Each file compiles from disk with gsc-tool at each map load. main() runs before the
// map main, init() runs after it. Results and errors go to mw120rproxy.gsc.log.
namespace customgsc {

// IW8 1.20 ScriptFile (asset type 0x34).
struct ScriptFile {
    const char* name;
    int32_t compressedLen;
    int32_t len;
    int32_t bytecodeLen;
    int32_t pad;
    const uint8_t* buffer;
    const uint8_t* bytecode;
};
static_assert(sizeof(ScriptFile) == 0x28);

// IW8 1.20 RawFile, as ProcessScriptFile passes it to DB_GetRawBuffer.
struct RawFile {
    const char* name;
    int32_t compressedLen;
    int32_t len;
    const uint8_t* buffer;
};
static_assert(sizeof(RawFile) == 0x18);

struct XBlock {
    uint8_t* data;
    uint64_t size;
};

hook::Status Install(uintptr_t imageBase, int reserveKb);
}
