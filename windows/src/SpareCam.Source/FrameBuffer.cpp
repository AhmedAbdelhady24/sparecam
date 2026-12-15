#include "FrameBuffer.h"

#include <cstring>
#include <shlobj.h>
#include <string>
#include <vector>

namespace {
HANDLE g_file = INVALID_HANDLE_VALUE;
HANDLE g_mapping = nullptr;
HANDLE g_mutex = nullptr;
FrameHeader* g_view = nullptr;
bool g_usedLocalFallback = false;

void FillEveryoneSa(SECURITY_DESCRIPTOR* sd, SECURITY_ATTRIBUTES* sa) {
    InitializeSecurityDescriptor(sd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(sd, TRUE, nullptr, FALSE);
    sa->nLength = sizeof(*sa);
    sa->lpSecurityDescriptor = sd;
    sa->bInheritHandle = FALSE;
}

std::wstring JoinPath(const std::wstring& dir, const wchar_t* leaf) {
    if (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) {
        return dir + leaf;
    }
    return dir + L"\\" + leaf;
}

std::wstring CommonAppDataRoot() {
    wchar_t programData[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_COMMON_APPDATA, nullptr, SHGFP_TYPE_CURRENT, programData))) {
        return programData;
    }
    return L"C:\\ProgramData";
}

std::wstring PublicRoot() {
    wchar_t publicDir[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_COMMON_DOCUMENTS, nullptr, SHGFP_TYPE_CURRENT, publicDir))) {
        // Prefer Public profile root when available.
    }
    wchar_t profile[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"PUBLIC", profile, MAX_PATH) > 0) {
        return profile;
    }
    return L"C:\\Users\\Public";
}

HRESULT EnsureDirectory(const std::wstring& dir) {
    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa;
    FillEveryoneSa(&sd, &sa);
    if (CreateDirectoryW(dir.c_str(), &sa) || GetLastError() == ERROR_ALREADY_EXISTS) {
        return S_OK;
    }
    return HRESULT_FROM_WIN32(GetLastError());
}

HANDLE CreateSharedMutex() {
    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa;
    FillEveryoneSa(&sd, &sa);
    HANDLE mutex = CreateMutexW(&sa, FALSE, L"Global\\SpareCamFrameMutex");
    if (!mutex) {
        mutex = CreateMutexW(&sa, FALSE, L"Local\\SpareCamFrameMutex");
    }
    return mutex;
}

bool MapFileBackedBuffer(const std::wstring& filePath) {
    const size_t slash = filePath.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return false;
    }
    if (FAILED(EnsureDirectory(filePath.substr(0, slash)))) {
        // Directory may already exist with usable ACLs from the installer.
    }

    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa;
    FillEveryoneSa(&sd, &sa);
    HANDLE file = CreateFileW(
        filePath.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        &sa,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    LARGE_INTEGER existing{};
    if (!GetFileSizeEx(file, &existing)) {
        CloseHandle(file);
        return false;
    }

    // CRITICAL: never call SetEndOfFile on a file that another process already
    // mapped — that fails with ERROR_USER_MAPPED_FILE and left Frame Server
    // unable to open the buffer (black virtual-camera frames).
    if (existing.QuadPart < static_cast<LONGLONG>(kFrameBytes)) {
        LARGE_INTEGER size;
        size.QuadPart = static_cast<LONGLONG>(kFrameBytes);
        if (!SetFilePointerEx(file, size, nullptr, FILE_BEGIN) || !SetEndOfFile(file)) {
            const DWORD err = GetLastError();
            if (!GetFileSizeEx(file, &existing) ||
                existing.QuadPart < static_cast<LONGLONG>(kFrameBytes)) {
                CloseHandle(file);
                SetLastError(err);
                return false;
            }
        }
    }

    HANDLE mapping = CreateFileMappingW(file, &sa, PAGE_READWRITE, 0, kFrameBytes, nullptr);
    if (!mapping) {
        CloseHandle(file);
        return false;
    }
    void* view = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, kFrameBytes);
    if (!view) {
        CloseHandle(mapping);
        CloseHandle(file);
        return false;
    }

    g_file = file;
    g_mapping = mapping;
    g_view = static_cast<FrameHeader*>(view);
    g_mutex = CreateSharedMutex();
    g_usedLocalFallback = false;
    if (g_view->magic != kFrameMagic) {
        ZeroMemory(g_view, sizeof(FrameHeader));
    }
    return true;
}

bool MapLocalFallback() {
    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa;
    FillEveryoneSa(&sd, &sa);
    HANDLE mapping = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        &sa,
        PAGE_READWRITE,
        0,
        kFrameBytes,
        L"Local\\SpareCamFrame");
    if (!mapping) {
        return false;
    }
    const DWORD mapStatus = GetLastError();
    void* view = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, kFrameBytes);
    if (!view) {
        CloseHandle(mapping);
        return false;
    }
    g_mapping = mapping;
    g_view = static_cast<FrameHeader*>(view);
    g_mutex = CreateSharedMutex();
    g_usedLocalFallback = true;
    if (mapStatus != ERROR_ALREADY_EXISTS) {
        ZeroMemory(g_view, sizeof(FrameHeader));
    }
    return true;
}
}

HRESULT FrameBufferEnsure() {
    if (g_view) {
        return S_OK;
    }

    const std::vector<std::wstring> candidates = {
        JoinPath(JoinPath(CommonAppDataRoot(), L"SpareCam"), L"frame.dat"),
        JoinPath(JoinPath(PublicRoot(), L"SpareCam"), L"frame.dat"),
    };
    for (const auto& path : candidates) {
        if (MapFileBackedBuffer(path)) {
            return S_OK;
        }
    }

    // Last resort: same-session Local\ mapping (Frame Server will not see this).
    if (MapLocalFallback()) {
        return S_OK;
    }
    return HRESULT_FROM_WIN32(GetLastError() ? GetLastError() : ERROR_ACCESS_DENIED);
}

bool FrameBufferUsedLocalFallback() {
    return g_usedLocalFallback;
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
    // Ensure payload is visible to other processes before releasing the mutex.
    MemoryBarrier();
    FlushViewOfFile(g_view, sizeof(FrameHeader) + static_cast<SIZE_T>(size));
    if (g_mutex) {
        ReleaseMutex(g_mutex);
    }
    return S_OK;
}

HRESULT FrameBufferRead(uint8_t* dest, uint32_t destBytes, uint32_t* width, uint32_t* height, uint64_t* ptsUs) {
    if (!dest || !width || !height || !ptsUs) {
        return E_POINTER;
    }
    HRESULT hr = FrameBufferEnsure();
    if (FAILED(hr)) {
        return hr;
    }
    if (g_mutex) {
        WaitForSingleObject(g_mutex, 50);
    }
    MemoryBarrier();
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
