#include "renderdoc_capture.h"
#include "imports.h"
#include "logger.h"
#include "thirdparty/renderdoc/renderdoc_app.h"

#include <cwchar>

namespace renderdoccapture {
namespace {
bool HasCommandLineFlag(const wchar_t* flag) {
    const wchar_t* line = GetCommandLineW();
    const size_t flagLen = wcslen(flag);
    for (const wchar_t* hit = line; (hit = wcsstr(hit, flag)) != nullptr; hit += flagLen) {
        const bool startOk = hit == line || hit[-1] == L' ' || hit[-1] == L'\t' || hit[-1] == L'"';
        const wchar_t end = hit[flagLen];
        const bool endOk = end == 0 || end == L' ' || end == L'\t' || end == L'"';
        if (startOk && endOk)
            return true;
    }
    return false;
}

bool FileExists(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring DirectoryOf(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

std::wstring DllInFolder(std::wstring folder) {
    if (!folder.empty() && folder.back() != L'\\' && folder.back() != L'/')
        folder += L'\\';
    return folder + L"renderdoc.dll";
}

std::wstring FromConfig(const std::wstring& configuredPath) {
    if (configuredPath.empty())
        return {};
    const bool isDll = configuredPath.size() > 4 &&
                       _wcsicmp(configuredPath.c_str() + configuredPath.size() - 4, L".dll") == 0;
    return isDll ? configuredPath : DllInFolder(configuredPath);
}

std::wstring FromRegistry() {
    wchar_t value[MAX_PATH]{};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes\\RenderDoc.RDCCapture.1\\DefaultIcon",
                     nullptr, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, value,
                     &size) != ERROR_SUCCESS)
        return {};
    std::wstring ui = value;
    if (!ui.empty() && ui.front() == L'"')
        ui = ui.substr(1, ui.find(L'"', 1) - 1);
    const size_t iconIndex = ui.find(L',');
    if (iconIndex != std::wstring::npos)
        ui.resize(iconIndex);
    const std::wstring folder = DirectoryOf(ui);
    return folder.empty() ? std::wstring() : DllInFolder(folder);
}

std::wstring FromProgramFiles() {
    wchar_t folder[MAX_PATH]{};
    const DWORD len = GetEnvironmentVariableW(L"ProgramFiles", folder, MAX_PATH);
    if (!len || len >= MAX_PATH)
        return {};
    return DllInFolder(std::wstring(folder) + L"\\RenderDoc");
}

std::string ToUtf8(const std::wstring& text) {
    const int len = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1)
        return {};
    std::string out(size_t(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring CaptureTemplate() {
    wchar_t exe[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (!len || len >= MAX_PATH)
        return {};
    return DirectoryOf(exe) + L"\\renderdoc\\mw120r";
}

HMODULE LoadRenderDoc(const std::wstring& configuredPath) {
    if (HMODULE loaded = imp::GetModule(L"renderdoc.dll")) {
        LOG_INFO("RenderDoc", "renderdoc.dll already in the process (launched from RenderDoc)");
        return loaded;
    }
    for (const std::wstring& candidate : {FromConfig(configuredPath), FromRegistry(), FromProgramFiles()}) {
        if (candidate.empty() || !FileExists(candidate))
            continue;
        if (HMODULE module = imp::LoadLib(candidate.c_str())) {
            LOG_INFO("RenderDoc", "loaded %s", ToUtf8(candidate).c_str());
            return module;
        }
        LOG_ERR("RenderDoc", "LoadLibrary failed for %s (%lu)", ToUtf8(candidate).c_str(),
                GetLastError());
    }
    return nullptr;
}
}

bool Requested(bool configEnabled) {
    return configEnabled || HasCommandLineFlag(L"-renderdoc");
}

void Load(const std::wstring& configuredPath) {
    HMODULE module = LoadRenderDoc(configuredPath);
    if (!module) {
        LOG_ERR("RenderDoc",
                "renderdoc.dll not found; install RenderDoc or set renderdoc_path in mw120rproxy.ini");
        return;
    }
    const auto getApi = reinterpret_cast<pRENDERDOC_GetAPI>(imp::GetProc(module, "RENDERDOC_GetAPI"));
    RENDERDOC_API_1_6_0* api = nullptr;
    if (!getApi || getApi(eRENDERDOC_API_Version_1_6_0, reinterpret_cast<void**>(&api)) != 1 || !api) {
        LOG_ERR("RenderDoc", "RENDERDOC_GetAPI 1.6.0 failed; RenderDoc is too old or not loaded");
        return;
    }
    int major = 0, minor = 0, patch = 0;
    api->GetAPIVersion(&major, &minor, &patch);
    const std::string captureTemplate = ToUtf8(CaptureTemplate());
    if (!captureTemplate.empty())
        api->SetCaptureFilePathTemplate(captureTemplate.c_str());
    RENDERDOC_InputButton keys[] = {eRENDERDOC_Key_F12, eRENDERDOC_Key_PrtScrn};
    api->SetCaptureKeys(keys, int(_countof(keys)));
    LOG_INFO("RenderDoc", "in-app API %d.%d.%d ready; F12 or PrintScreen captures to %s_*.rdc",
             major, minor, patch, api->GetCaptureFilePathTemplate());
}
}
