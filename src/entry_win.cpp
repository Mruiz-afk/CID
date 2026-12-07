// Windows entry point, with Chromium's sandbox.
//
// CEF's bootstrap.exe, shipped as cid.exe, starts the sandbox and loads this DLL (cid.dll)
// in every process. It has no Qt: subprocesses (renderers, GPU, network…) stop in
// CefExecuteProcess, and only the browser process loads the Qt application
// (cid_ui.dll). That way Qt is never loaded into a sandboxed renderer.
#include <windows.h>

#include <string>

#include "renderer.h"
#include "include/cef_app.h"
#include "include/cef_sandbox_win.h"

namespace {

using RunUiFn = int (*)(HINSTANCE, void *);

} // namespace

CEF_BOOTSTRAP_EXPORT int RunWinMain(HINSTANCE instance, LPWSTR, int, void *sandboxInfo, cef_version_info_t *)
{
    const int code = CefExecuteProcess(CefMainArgs(instance), newSubprocessApp(), sandboxInfo);
    if (code >= 0)
        return code;
    // The browser process: the Qt application, next to this DLL.
    wchar_t path[MAX_PATH];
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&RunWinMain), &self);
    const DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
    std::wstring ui(path, n);
    ui = ui.substr(0, ui.find_last_of(L"\\/") + 1) + L"cid_ui.dll";
    HMODULE module = LoadLibraryExW(ui.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    auto runUi = module ? reinterpret_cast<RunUiFn>(GetProcAddress(module, "RunUi")) : nullptr;
    if (!runUi) {
        MessageBoxW(nullptr, L"cid_ui.dll could not be loaded.", L"CID", MB_ICONERROR);
        return 1;
    }
    return runUi(instance, sandboxInfo);
}
