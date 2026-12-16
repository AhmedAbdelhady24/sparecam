#include "SourceLog.h"

#include <windows.h>
#include <sddl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace {
HANDLE g_log = INVALID_HANDLE_VALUE;
CRITICAL_SECTION g_logCs;
bool g_logCsInit = false;

constexpr wchar_t kLogPath[] = L"C:\\ProgramData\\SpareCam\\source.log";
constexpr wchar_t kFsMarker[] = L"C:\\ProgramData\\SpareCam\\fs.ok";
constexpr wchar_t kLogDir[] = L"C:\\ProgramData\\SpareCam";

void EnsureCs() {
    if (!g_logCsInit) {
        InitializeCriticalSection(&g_logCs);
        g_logCsInit = true;
    }
}

void EnsureDirOpenAcl() {
    // Everyone + Local Service + SYSTEM + Admins — Frame Server must append.
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:P(A;;FA;;;WD)(A;;FA;;;LS)(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;IU)",
            SDDL_REVISION_1,
            &sd,
            nullptr)) {
        CreateDirectoryW(kLogDir, nullptr);
        return;
    }
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = sd;
    CreateDirectoryW(kLogDir, &sa);
    LocalFree(sd);
}

bool OpenLog() {
    if (g_log != INVALID_HANDLE_VALUE) {
        return true;
    }
    EnsureDirOpenAcl();
    SECURITY_DESCRIPTOR nullSd;
    InitializeSecurityDescriptor(&nullSd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(&nullSd, TRUE, nullptr, FALSE);
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = &nullSd;
    g_log = CreateFileW(
        kLogPath,
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        &sa,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (g_log == INVALID_HANDLE_VALUE) {
        return false;
    }
    SetFilePointer(g_log, 0, nullptr, FILE_END);
    return true;
}

void WriteFsMarkerIfSessionZero() {
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    if (session != 0) {
        return;
    }
    EnsureDirOpenAcl();
    SECURITY_DESCRIPTOR nullSd;
    InitializeSecurityDescriptor(&nullSd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(&nullSd, TRUE, nullptr, FALSE);
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = &nullSd;
    HANDLE file = CreateFileW(
        kFsMarker,
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &sa,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    char line[128];
    const int n = snprintf(line, sizeof(line), "session=0 CreateSample pid=%lu\r\n", GetCurrentProcessId());
    if (n > 0) {
        DWORD written = 0;
        WriteFile(file, line, static_cast<DWORD>(n), &written, nullptr);
    }
    CloseHandle(file);
}

void WriteLine(const char* line) {
    EnsureCs();
    EnterCriticalSection(&g_logCs);
    OutputDebugStringA(line);
    if (OpenLog()) {
        DWORD written = 0;
        WriteFile(g_log, line, static_cast<DWORD>(strlen(line)), &written, nullptr);
        FlushFileBuffers(g_log);
    }
    LeaveCriticalSection(&g_logCs);
}

void Prefix(char* buf, size_t bufBytes, int* used) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    wchar_t user[128] = L"?";
    DWORD userLen = 128;
    GetUserNameW(user, &userLen);

    char userUtf8[160] = {};
    WideCharToMultiByte(CP_UTF8, 0, user, -1, userUtf8, sizeof(userUtf8) - 1, nullptr, nullptr);

    *used = snprintf(
        buf,
        bufBytes,
        "%04u-%02u-%02u %02u:%02u:%02u.%03u pid=%lu session=%lu user=%s ",
        st.wYear,
        st.wMonth,
        st.wDay,
        st.wHour,
        st.wMinute,
        st.wSecond,
        st.wMilliseconds,
        GetCurrentProcessId(),
        session,
        userUtf8);
    if (*used < 0) {
        *used = 0;
    }
}
}

void SourceLog(const char* fmt, ...) {
    char body[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(body, sizeof(body), fmt, args);
    va_end(args);

    char line[1400];
    int prefixLen = 0;
    Prefix(line, sizeof(line), &prefixLen);
    snprintf(line + prefixLen, sizeof(line) - static_cast<size_t>(prefixLen), "%s\r\n", body);
    WriteLine(line);

    if (strstr(body, "CreateSample") != nullptr) {
        WriteFsMarkerIfSessionZero();
    }
}

void SourceLogW(const wchar_t* fmt, ...) {
    wchar_t bodyW[768];
    va_list args;
    va_start(args, fmt);
    _vsnwprintf_s(bodyW, _TRUNCATE, fmt, args);
    va_end(args);

    char body[1024];
    WideCharToMultiByte(CP_UTF8, 0, bodyW, -1, body, sizeof(body) - 1, nullptr, nullptr);

    char line[1400];
    int prefixLen = 0;
    Prefix(line, sizeof(line), &prefixLen);
    snprintf(line + prefixLen, sizeof(line) - static_cast<size_t>(prefixLen), "%s\r\n", body);
    WriteLine(line);
}
