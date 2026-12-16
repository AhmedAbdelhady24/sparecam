#include "SourceLog.h"

#include <shlobj.h>
#include <stdio.h>
#include <string>
#include <windows.h>

namespace {
HANDLE g_log = INVALID_HANDLE_VALUE;
CRITICAL_SECTION g_logCs;
bool g_logCsInit = false;

void EnsureCs() {
    if (!g_logCsInit) {
        InitializeCriticalSection(&g_logCs);
        g_logCsInit = true;
    }
}

std::wstring LogPath() {
    wchar_t programData[MAX_PATH] = {};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_COMMON_APPDATA, nullptr, SHGFP_TYPE_CURRENT, programData))) {
        return L"C:\\ProgramData\\SpareCam\\source.log";
    }
    return std::wstring(programData) + L"\\SpareCam\\source.log";
}

bool OpenLog() {
    if (g_log != INVALID_HANDLE_VALUE) {
        return true;
    }
    const std::wstring path = LogPath();
    const size_t slash = path.find_last_of(L'\\');
    if (slash != std::wstring::npos) {
        CreateDirectoryW(path.substr(0, slash).c_str(), nullptr);
    }
    // NULL DACL so Frame Server (Local Service) can append alongside the app.
    SECURITY_DESCRIPTOR sd;
    InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(&sd, TRUE, nullptr, FALSE);
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = &sd;
    sa.bInheritHandle = FALSE;
    g_log = CreateFileW(
        path.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        &sa,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (g_log == INVALID_HANDLE_VALUE) {
        return false;
    }
    // Append: seek end after open.
    SetFilePointer(g_log, 0, nullptr, FILE_END);
    return true;
}

void WriteLine(const char* line) {
    EnsureCs();
    EnterCriticalSection(&g_logCs);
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
