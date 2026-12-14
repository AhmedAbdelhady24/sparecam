#include "MediaSource.h"

#include <shlobj.h>
#include <string>

extern HRESULT SpareCamCreateClassFactory(REFIID riid, void** ppv);

namespace {
HMODULE g_instance = nullptr;

const wchar_t* kClsidPath = L"Software\\Classes\\CLSID\\{6F1C8A24-9B37-4E5D-A1C0-7D2E4B8F91A6}";

HRESULT WriteRegistration(HKEY root) {
    wchar_t path[MAX_PATH];
    if (!GetModuleFileNameW(g_instance, path, MAX_PATH)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(root, kClsidPath, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) {
        return HRESULT_FROM_WIN32(status);
    }
    const wchar_t* name = L"SpareCam Media Source";
    RegSetValueExW(key, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(name), static_cast<DWORD>((wcslen(name) + 1) * sizeof(wchar_t)));
    RegCloseKey(key);

    const std::wstring inprocPath = std::wstring(kClsidPath) + L"\\InprocServer32";
    status = RegCreateKeyExW(root, inprocPath.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) {
        return HRESULT_FROM_WIN32(status);
    }
    RegSetValueExW(key, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(path), static_cast<DWORD>((wcslen(path) + 1) * sizeof(wchar_t)));
    const wchar_t* threading = L"Both";
    RegSetValueExW(key, L"ThreadingModel", 0, REG_SZ, reinterpret_cast<const BYTE*>(threading), static_cast<DWORD>((wcslen(threading) + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return S_OK;
}

HRESULT DeleteRegistration(HKEY root) {
    const std::wstring inprocPath = std::wstring(kClsidPath) + L"\\InprocServer32";
    RegDeleteKeyW(root, inprocPath.c_str());
    RegDeleteKeyW(root, kClsidPath);
    return S_OK;
}
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_instance = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (clsid != SpareCamSourceClsid()) return CLASS_E_CLASSNOTAVAILABLE;
    return SpareCamCreateClassFactory(riid, ppv);
}

STDAPI DllCanUnloadNow() {
    return ModuleLocks() == 0 ? S_OK : S_FALSE;
}

STDAPI DllRegisterServer() {
    // Frame Server (LocalService) only sees HKLM. HKCU-only registration makes
    // IMFVirtualCamera::Start fail with E_ACCESSDENIED even when Activate works.
    if (!IsUserAnAdmin()) {
        return HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED);
    }
    // Keep HKCU in sync for the creating user, but HKLM is authoritative.
    WriteRegistration(HKEY_CURRENT_USER);
    return WriteRegistration(HKEY_LOCAL_MACHINE);
}

STDAPI DllUnregisterServer() {
    DeleteRegistration(HKEY_CURRENT_USER);
    if (IsUserAnAdmin()) {
        DeleteRegistration(HKEY_LOCAL_MACHINE);
    }
    return S_OK;
}

extern "C" __declspec(dllexport) int SpareCam_Register() {
    return DllRegisterServer();
}

extern "C" __declspec(dllexport) int SpareCam_Unregister() {
    return DllUnregisterServer();
}
