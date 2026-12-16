#include "FrameBuffer.h"
#include "SourceLog.h"

#include <aclapi.h>
#include <cstring>
#include <sddl.h>
#include <shlobj.h>
#include <string>
#include <vector>

namespace {
HANDLE g_file = INVALID_HANDLE_VALUE;
HANDLE g_mutex = nullptr;
bool g_usedLocalFallback = false;
bool g_mutexIsGlobal = false;
std::wstring g_mappedPath;

// Coherent cross-process bus: ReadFile/WriteFile under a Global\ mutex.
// Unnamed CreateFileMapping views of the same file are NOT coherent (MSDN) — that left
// Teams black while in-app preview worked. Public\ fallback also split the app and
// Frame Server onto different files; ProgramData only.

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

bool ApplyFrameBusAcl(const std::wstring& path) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    // SYSTEM + Administrators full; LocalService + Users + Everyone modify. Protected DACL.
    const wchar_t* sddl =
        L"D:PAI(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;LS)(A;OICI;0x1301bf;;;BU)(A;OICI;0x1301bf;;;WD)";
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr)) {
        SourceLog("ApplyFrameBusAcl ConvertSDDL failed err=%lu path", GetLastError());
        return false;
    }
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    PACL dacl = nullptr;
    if (!GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted) || !present || !dacl) {
        LocalFree(sd);
        return false;
    }
    const DWORD err = SetNamedSecurityInfoW(
        const_cast<LPWSTR>(path.c_str()),
        SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
        nullptr,
        nullptr,
        dacl,
        nullptr);
    LocalFree(sd);
    if (err != ERROR_SUCCESS) {
        SourceLog("ApplyFrameBusAcl SetNamedSecurityInfo failed err=%lu", err);
    }
    return err == ERROR_SUCCESS;
}

HRESULT EnsureDirectory(const std::wstring& dir) {
    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa;
    FillEveryoneSa(&sd, &sa);
    if (!CreateDirectoryW(dir.c_str(), &sa) && GetLastError() != ERROR_ALREADY_EXISTS) {
        const DWORD err = GetLastError();
        SourceLog("EnsureDirectory CreateDirectory failed err=%lu", err);
        return HRESULT_FROM_WIN32(err);
    }
    ApplyFrameBusAcl(dir);
    return S_OK;
}

HANDLE CreateSharedMutex(bool* isGlobal) {
    *isGlobal = false;
    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa;
    FillEveryoneSa(&sd, &sa);
    // Global\ is visible to Frame Server in session 0. Creating a Global\ mutex does not
    // require SeCreateGlobalPrivilege (that privilege is for file-mapping objects).
    HANDLE mutex = CreateMutexW(&sa, FALSE, L"Global\\SpareCamFrameMutex");
    if (mutex) {
        *isGlobal = true;
        return mutex;
    }
    const DWORD globalErr = GetLastError();
    SourceLog("CreateMutex Global\\SpareCamFrameMutex failed err=%lu — Frame Server may not share the lock", globalErr);
    mutex = CreateMutexW(&sa, FALSE, L"Local\\SpareCamFrameMutex");
    if (!mutex) {
        SourceLog("CreateMutex Local\\SpareCamFrameMutex failed err=%lu", GetLastError());
    }
    return mutex;
}

bool OpenFrameFile(const std::wstring& filePath) {
    const size_t slash = filePath.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return false;
    }
    if (FAILED(EnsureDirectory(filePath.substr(0, slash)))) {
        return false;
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
        SourceLog("OpenFrameFile CreateFile failed err=%lu", GetLastError());
        SourceLogW(L"OpenFrameFile path=%s", filePath.c_str());
        return false;
    }
    ApplyFrameBusAcl(filePath);

    LARGE_INTEGER existing{};
    if (!GetFileSizeEx(file, &existing)) {
        CloseHandle(file);
        return false;
    }

    if (existing.QuadPart < static_cast<LONGLONG>(kFrameBytes)) {
        LARGE_INTEGER size;
        size.QuadPart = static_cast<LONGLONG>(kFrameBytes);
        if (!SetFilePointerEx(file, size, nullptr, FILE_BEGIN) || !SetEndOfFile(file)) {
            const DWORD err = GetLastError();
            if (!GetFileSizeEx(file, &existing) ||
                existing.QuadPart < static_cast<LONGLONG>(kFrameBytes)) {
                CloseHandle(file);
                SourceLog("OpenFrameFile grow failed err=%lu", err);
                SetLastError(err);
                return false;
            }
        }
    }

    bool mutexGlobal = false;
    HANDLE mutex = CreateSharedMutex(&mutexGlobal);
    g_file = file;
    g_mutex = mutex;
    g_mutexIsGlobal = mutexGlobal;
    g_usedLocalFallback = false;
    g_mappedPath = filePath;
    SourceLogW(L"OpenFrameFile OK path=%s mutexGlobal=%d", filePath.c_str(), mutexGlobal ? 1 : 0);
    return true;
}

bool LockBus(DWORD timeoutMs) {
    if (!g_mutex) {
        return true;
    }
    const DWORD wait = WaitForSingleObject(g_mutex, timeoutMs);
    return wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
}

void UnlockBus() {
    if (g_mutex) {
        ReleaseMutex(g_mutex);
    }
}
}

HRESULT FrameBufferEnsure() {
    if (g_file != INVALID_HANDLE_VALUE) {
        return S_OK;
    }

    // ProgramData only. Public\ fallback let the app and Local Service Frame Server open
    // different files → Teams listed SpareCam but stayed black.
    const std::wstring path = JoinPath(JoinPath(CommonAppDataRoot(), L"SpareCam"), L"frame.dat");
    if (OpenFrameFile(path)) {
        return S_OK;
    }

    g_usedLocalFallback = false;
    g_mappedPath.clear();
    SourceLog("FrameBufferEnsure ACCESS_DENIED for ProgramData frame.dat");
    return HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED);
}

bool FrameBufferUsedLocalFallback() {
    return g_usedLocalFallback;
}

const wchar_t* FrameBufferMappedPath() {
    return g_mappedPath.empty() ? L"" : g_mappedPath.c_str();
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
    // Writes can take >50ms (720p + FlushFileBuffers). Readers must wait long enough.
    if (!LockBus(2000)) {
        SourceLog("FrameBufferWrite LockBus timeout");
        return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    }

    FrameHeader header{};
    header.magic = kFrameMagic;
    header.width = static_cast<uint32_t>(width);
    header.height = static_cast<uint32_t>(height);
    header.stride = static_cast<uint32_t>(width);
    header.ptsUs = static_cast<uint64_t>(ptsUs);
    header.payloadBytes = static_cast<uint32_t>(size);
    header.flags = kFrameFlagActive;

    LARGE_INTEGER zero{};
    if (!SetFilePointerEx(g_file, zero, nullptr, FILE_BEGIN)) {
        const DWORD err = GetLastError();
        UnlockBus();
        return HRESULT_FROM_WIN32(err);
    }

    FrameHeader previous{};
    DWORD readBytes = 0;
    if (ReadFile(g_file, &previous, sizeof(previous), &readBytes, nullptr) &&
        readBytes == sizeof(previous) &&
        previous.magic == kFrameMagic) {
        header.frameIndex = previous.frameIndex + 1;
    } else {
        header.frameIndex = 1;
    }

    if (!SetFilePointerEx(g_file, zero, nullptr, FILE_BEGIN)) {
        const DWORD err = GetLastError();
        UnlockBus();
        return HRESULT_FROM_WIN32(err);
    }

    DWORD written = 0;
    if (!WriteFile(g_file, &header, sizeof(header), &written, nullptr) || written != sizeof(header)) {
        const DWORD err = GetLastError();
        UnlockBus();
        SourceLog("FrameBufferWrite header failed err=%lu", err);
        return HRESULT_FROM_WIN32(err);
    }
    written = 0;
    if (!WriteFile(g_file, nv12, static_cast<DWORD>(size), &written, nullptr) ||
        written != static_cast<DWORD>(size)) {
        const DWORD err = GetLastError();
        UnlockBus();
        SourceLog("FrameBufferWrite payload failed err=%lu", err);
        return HRESULT_FROM_WIN32(err);
    }
    FlushFileBuffers(g_file);
    UnlockBus();

    if ((header.frameIndex % 30) == 1) {
        SourceLog(
            "FrameBufferWrite ok idx=%llu %ux%u bytes=%u mutexGlobal=%d",
            static_cast<unsigned long long>(header.frameIndex),
            header.width,
            header.height,
            header.payloadBytes,
            g_mutexIsGlobal ? 1 : 0);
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
    // Frame Server RequestSample is frequent; wait out an in-flight 720p flush.
    if (!LockBus(2000)) {
        return S_FALSE;
    }

    LARGE_INTEGER zero{};
    if (!SetFilePointerEx(g_file, zero, nullptr, FILE_BEGIN)) {
        UnlockBus();
        return HRESULT_FROM_WIN32(GetLastError());
    }

    FrameHeader header{};
    DWORD readBytes = 0;
    if (!ReadFile(g_file, &header, sizeof(header), &readBytes, nullptr) || readBytes != sizeof(header)) {
        UnlockBus();
        return S_FALSE;
    }

    const bool active =
        header.magic == kFrameMagic &&
        (header.flags & kFrameFlagActive) != 0 &&
        header.payloadBytes > 0 &&
        header.payloadBytes <= destBytes &&
        header.payloadBytes + sizeof(FrameHeader) <= kFrameBytes;

    if (!active) {
        UnlockBus();
        return S_FALSE;
    }

    readBytes = 0;
    if (!ReadFile(g_file, dest, header.payloadBytes, &readBytes, nullptr) ||
        readBytes != header.payloadBytes) {
        UnlockBus();
        return S_FALSE;
    }

    *width = header.width;
    *height = header.height;
    *ptsUs = header.ptsUs;
    UnlockBus();
    return S_OK;
}
