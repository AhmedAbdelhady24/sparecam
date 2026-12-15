#include "FrameBuffer.h"

#include <cstring>
#include <shlobj.h>
#include <string>

namespace {
HANDLE g_file = INVALID_HANDLE_VALUE;
HANDLE g_mapping = nullptr;
HANDLE g_mutex = nullptr;
FrameHeader* g_view = nullptr;

void FillEveryoneSa(SECURITY_DESCRIPTOR* sd, SECURITY_ATTRIBUTES* sa) {
    InitializeSecurityDescriptor(sd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(sd, TRUE, nullptr, FALSE);
    sa->nLength = sizeof(*sa);
    sa->lpSecurityDescriptor = sd;
    sa->bInheritHandle = FALSE;
}

// Frame Server (session 0 / LocalService) and the desktop app (interactive session)
// must share frames. Named Local\ objects do not cross sessions, and Global\ requires
// SeCreateGlobalPrivilege. File-backed mapping under ProgramData works for both.
std::wstring FrameFilePath() {
    wchar_t programData[MAX_PATH] = {};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_COMMON_APPDATA, nullptr, SHGFP_TYPE_CURRENT, programData))) {
        return L"C:\\ProgramData\\SpareCam\\frame.dat";
    }
    return std::wstring(programData) + L"\\SpareCam\\frame.dat";
}

HRESULT EnsureFrameDirectory(const std::wstring& filePath) {
    const size_t slash = filePath.find_last_of(L'\\');
    if (slash == std::wstring::npos) return E_UNEXPECTED;
    const std::wstring dir = filePath.substr(0, slash);
    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa;
    FillEveryoneSa(&sd, &sa);
    if (!CreateDirectoryW(dir.c_str(), &sa) && GetLastError() != ERROR_ALREADY_EXISTS) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    return S_OK;
}

HANDLE CreateEveryoneMutex() {
    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa;
    FillEveryoneSa(&sd, &sa);
    // Prefer Global so Frame Server and the app share one lock; fall back if denied.
    HANDLE mutex = CreateMutexW(&sa, FALSE, L"Global\\SpareCamFrameMutex");
    if (!mutex) {
        mutex = CreateMutexW(&sa, FALSE, L"Local\\SpareCamFrameMutex");
    }
    return mutex;
}
}

HRESULT FrameBufferEnsure() {
    if (g_view) {
        return S_OK;
    }
    const std::wstring path = FrameFilePath();
    HRESULT hr = EnsureFrameDirectory(path);
    if (FAILED(hr)) return hr;

    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa;
    FillEveryoneSa(&sd, &sa);
    g_file = CreateFileW(
        path.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &sa,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (g_file == INVALID_HANDLE_VALUE) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    LARGE_INTEGER size;
    size.QuadPart = static_cast<LONGLONG>(kFrameBytes);
    if (!SetFilePointerEx(g_file, size, nullptr, FILE_BEGIN) || !SetEndOfFile(g_file)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    g_mapping = CreateFileMappingW(g_file, &sa, PAGE_READWRITE, 0, kFrameBytes, nullptr);
    if (!g_mapping) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    g_view = static_cast<FrameHeader*>(MapViewOfFile(g_mapping, FILE_MAP_ALL_ACCESS, 0, 0, kFrameBytes));
    if (!g_view) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    g_mutex = CreateEveryoneMutex();
    if (GetFileSize(g_file, nullptr) == kFrameBytes && g_view->magic != kFrameMagic) {
        ZeroMemory(g_view, sizeof(FrameHeader));
    }
    return S_OK;
}

HRESULT FrameBufferWrite(int width, int height, const uint8_t* nv12, int size, int64_t ptsUs) {
    if (width <= 0 || height <= 0 || nv12 == nullptr || size <= 0) {
        return E_INVALIDARG;
    }
    if (static_cast<DWORD>(size) + sizeof(FrameHeader) > kFrameBytes) {
        return E_INVALIDARG;
    }
    HRESULT hr = FrameBufferEnsure();
    if (FAILED(hr)) {
        return hr;
    }
    if (g_mutex) {
        WaitForSingleObject(g_mutex, 200);
    }
    auto* pixels = reinterpret_cast<uint8_t*>(g_view) + sizeof(FrameHeader);
    memcpy(pixels, nv12, static_cast<size_t>(size));
    g_view->width = static_cast<uint32_t>(width);
    g_view->height = static_cast<uint32_t>(height);
    g_view->stride = static_cast<uint32_t>(width);
    g_view->ptsUs = static_cast<uint64_t>(ptsUs);
    g_view->payloadBytes = static_cast<uint32_t>(size);
    g_view->frameIndex += 1;
    g_view->flags = kFrameFlagActive;
    g_view->magic = kFrameMagic;
    if (g_mutex) {
        ReleaseMutex(g_mutex);
    }
    return S_OK;
}

HRESULT FrameBufferRead(uint8_t* dest, uint32_t destBytes, uint32_t* width, uint32_t* height, uint64_t* ptsUs) {
    HRESULT hr = FrameBufferEnsure();
    if (FAILED(hr)) {
        return hr;
    }
    if (g_mutex) {
        WaitForSingleObject(g_mutex, 50);
    }
    const bool active = g_view->magic == kFrameMagic && (g_view->flags & kFrameFlagActive) != 0 && g_view->payloadBytes > 0;
    uint32_t w = 0;
    uint32_t h = 0;
    uint64_t pts = 0;
    uint32_t bytes = 0;
    if (active) {
        w = g_view->width;
        h = g_view->height;
        pts = g_view->ptsUs;
        bytes = g_view->payloadBytes;
        if (bytes <= destBytes && bytes + sizeof(FrameHeader) <= kFrameBytes) {
            memcpy(dest, reinterpret_cast<uint8_t*>(g_view) + sizeof(FrameHeader), bytes);
        } else {
            bytes = 0;
        }
    }
    if (g_mutex) {
        ReleaseMutex(g_mutex);
    }
    if (!active || bytes == 0) {
        return S_FALSE;
    }
    *width = w;
    *height = h;
    *ptsUs = pts;
    return S_OK;
}
