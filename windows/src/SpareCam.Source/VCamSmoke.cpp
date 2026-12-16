// Smoke-test Frame Server activation + a real shared-frame round trip.
// Exit 0 only when Activate+Start succeed AND a child process can read bytes
// written by this process through SpareCam_WriteFrame / SpareCam_ReadFrame.
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfvirtualcamera.h>
#include <stdio.h>
#include <string>
#include <vector>

namespace {
const CLSID kSourceClsid = {0x6F1C8A24, 0x9B37, 0x4E5D, {0xA1, 0xC0, 0x7D, 0x2E, 0x4B, 0x8F, 0x91, 0xA6}};

using DllRegisterServerFn = HRESULT(STDAPICALLTYPE*)();
using StartFn = int(__cdecl*)();
using StopFn = int(__cdecl*)();
using CreateFn = int(__cdecl*)();
using StageFn = const wchar_t*(__cdecl*)();
using WriteFn = int(__cdecl*)(int, int, const uint8_t*, int, int64_t);
using ReadFn = int(__cdecl*)(uint8_t*, uint32_t, uint32_t*, uint32_t*, uint64_t*);
using LocalFallbackFn = int(__cdecl*)();
using PathFn = const wchar_t*(__cdecl*)();

constexpr int kWidth = 64;
constexpr int kHeight = 48;
constexpr int kNv12Bytes = kWidth * kHeight * 3 / 2;
constexpr uint8_t kMarker = 0x5A;

void Fail(const char* stage, HRESULT hr) {
    printf("FAIL %s hr=0x%08lX\n", stage, static_cast<unsigned long>(hr));
}

bool IsNoInterface(HRESULT hr) {
    return hr == static_cast<HRESULT>(0x80004002L);
}

std::vector<uint8_t> MakeMarkerFrame() {
    std::vector<uint8_t> nv12(static_cast<size_t>(kNv12Bytes), 0x10);
    // Distinctive Y plane pattern a second process must observe.
    for (int i = 0; i < kWidth * kHeight; i += 7) {
        nv12[static_cast<size_t>(i)] = kMarker;
    }
    nv12[0] = 0xA1;
    nv12[1] = 0xB2;
    nv12[2] = 0xC3;
    nv12[3] = 0xD4;
    return nv12;
}

bool FrameMatches(const uint8_t* data, uint32_t bytes) {
    if (bytes < 4) return false;
    if (data[0] != 0xA1 || data[1] != 0xB2 || data[2] != 0xC3 || data[3] != 0xD4) {
        return false;
    }
    int markers = 0;
    const uint32_t yBytes = static_cast<uint32_t>(kWidth * kHeight);
    for (uint32_t i = 0; i < yBytes && i < bytes; i += 7) {
        if (data[i] == kMarker) {
            markers++;
        }
    }
    return markers >= 10;
}

HMODULE LoadSource(const wchar_t* dllPath) {
    return LoadLibraryW(dllPath);
}

int RunReadVerify(const wchar_t* dllPath) {
    HMODULE module = LoadSource(dllPath);
    if (!module) {
        printf("FAIL read-verify LoadLibrary err=%lu\n", GetLastError());
        return 7;
    }
    auto createBuffer = reinterpret_cast<CreateFn>(GetProcAddress(module, "SpareCam_CreateFrameBuffer"));
    auto readFrame = reinterpret_cast<ReadFn>(GetProcAddress(module, "SpareCam_ReadFrame"));
    auto localFallback = reinterpret_cast<LocalFallbackFn>(GetProcAddress(module, "SpareCam_FrameBufferIsLocalFallback"));
    auto bufferPath = reinterpret_cast<PathFn>(GetProcAddress(module, "SpareCam_FrameBufferPath"));
    if (!createBuffer || !readFrame) {
        printf("FAIL read-verify missing exports\n");
        FreeLibrary(module);
        return 7;
    }

    const int created = createBuffer();
    const wchar_t* path = bufferPath ? bufferPath() : L"";
    printf("read-verify CreateFrameBuffer -> 0x%08X localFallback=%d path=%ls\n",
           created,
           localFallback ? localFallback() : -1,
           path ? path : L"");
    if (created != 0) {
        Fail("read-verify CreateFrameBuffer", created);
        FreeLibrary(module);
        return 7;
    }
    if (localFallback && localFallback() != 0) {
        printf("FAIL read-verify using Local\\ fallback — Frame Server would not see frames\n");
        FreeLibrary(module);
        return 8;
    }
    if (!path || !wcsstr(path, L"Global\\SpareCam_Frames")) {
        printf("FAIL read-verify expected Global\\SpareCam_Frames mapping (got %ls)\n", path ? path : L"");
        FreeLibrary(module);
        return 8;
    }

    std::vector<uint8_t> dest(static_cast<size_t>(kNv12Bytes) + 64, 0);
    uint32_t width = 0;
    uint32_t height = 0;
    uint64_t pts = 0;
    int hr = S_FALSE;
    for (int attempt = 0; attempt < 50; ++attempt) {
        hr = readFrame(dest.data(), static_cast<uint32_t>(dest.size()), &width, &height, &pts);
        if (hr == S_OK && width == kWidth && height == kHeight && FrameMatches(dest.data(), kNv12Bytes)) {
            printf("OK cross-process frame bytes width=%u height=%u pts=%llu\n",
                   width,
                   height,
                   static_cast<unsigned long long>(pts));
            FreeLibrary(module);
            return 0;
        }
        Sleep(20);
    }
    printf("FAIL read-verify no matching frame hr=0x%08X width=%u height=%u\n", hr, width, height);
    FreeLibrary(module);
    return 7;
}

int SpawnReadVerify(const wchar_t* selfPath, const wchar_t* dllPath) {
    std::wstring cmd = L"\"";
    cmd += selfPath;
    cmd += L"\" \"";
    cmd += dllPath;
    cmd += L"\" --read-verify";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back(L'\0');
    if (!CreateProcessW(
            nullptr,
            mutableCmd.data(),
            nullptr,
            nullptr,
            FALSE,
            0,
            nullptr,
            nullptr,
            &si,
            &pi)) {
        printf("FAIL CreateProcess(read-verify) err=%lu\n", GetLastError());
        return 7;
    }
    WaitForSingleObject(pi.hProcess, 15000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    printf("read-verify child exit=%lu\n", code);
    return static_cast<int>(code);
}
}

int wmain(int argc, wchar_t** argv) {
    const wchar_t* dllPath = argc > 1 ? argv[1] : L"SpareCam.Source.dll";
    for (int i = 1; i < argc; ++i) {
        if (wcscmp(argv[i], L"--read-verify") == 0) {
            return RunReadVerify(dllPath);
        }
    }

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
        Fail("CoInitializeEx", hr);
        return 2;
    }

    HMODULE module = LoadSource(dllPath);
    if (!module) {
        printf("FAIL LoadLibrary(%ls) err=%lu\n", dllPath, GetLastError());
        CoUninitialize();
        return 2;
    }

    auto registerServer = reinterpret_cast<DllRegisterServerFn>(GetProcAddress(module, "DllRegisterServer"));
    auto createBuffer = reinterpret_cast<CreateFn>(GetProcAddress(module, "SpareCam_CreateFrameBuffer"));
    auto writeFrame = reinterpret_cast<WriteFn>(GetProcAddress(module, "SpareCam_WriteFrame"));
    auto readFrame = reinterpret_cast<ReadFn>(GetProcAddress(module, "SpareCam_ReadFrame"));
    auto localFallback = reinterpret_cast<LocalFallbackFn>(GetProcAddress(module, "SpareCam_FrameBufferIsLocalFallback"));
    auto bufferPath = reinterpret_cast<PathFn>(GetProcAddress(module, "SpareCam_FrameBufferPath"));
    auto startCamera = reinterpret_cast<StartFn>(GetProcAddress(module, "SpareCam_StartVirtualCamera"));
    auto stopCamera = reinterpret_cast<StopFn>(GetProcAddress(module, "SpareCam_StopVirtualCamera"));
    auto startStage = reinterpret_cast<StageFn>(GetProcAddress(module, "SpareCam_StartStage"));
    if (!registerServer || !createBuffer || !writeFrame || !readFrame || !startCamera || !stopCamera || !startStage) {
        printf("FAIL missing exports\n");
        FreeLibrary(module);
        CoUninitialize();
        return 2;
    }

    hr = registerServer();
    printf("DllRegisterServer -> 0x%08lX\n", static_cast<unsigned long>(hr));
    if (FAILED(hr)) {
        Fail("DllRegisterServer", hr);
        FreeLibrary(module);
        CoUninitialize();
        return 3;
    }

    const int created = createBuffer();
    const wchar_t* path = bufferPath ? bufferPath() : L"";
    printf("SpareCam_CreateFrameBuffer -> 0x%08X localFallback=%d path=%ls\n",
           created,
           localFallback ? localFallback() : -1,
           path ? path : L"");
    if (created != 0) {
        Fail("SpareCam_CreateFrameBuffer", created);
        FreeLibrary(module);
        CoUninitialize();
        return 3;
    }
    if (localFallback && localFallback() != 0) {
        printf("FAIL frame buffer fell back to Local\\ — virtual camera would stay black\n");
        FreeLibrary(module);
        CoUninitialize();
        return 8;
    }
    if (!path || !wcsstr(path, L"Global\\SpareCam_Frames")) {
        printf("FAIL expected Global\\SpareCam_Frames mapping for Frame Server (got %ls)\n", path ? path : L"");
        FreeLibrary(module);
        CoUninitialize();
        return 8;
    }
    printf("OK Global\\ frame mapping for Frame Server\n");

    const auto nv12 = MakeMarkerFrame();
    const int written = writeFrame(kWidth, kHeight, nv12.data(), static_cast<int>(nv12.size()), 123456789LL);
    printf("SpareCam_WriteFrame -> 0x%08X\n", written);
    if (written != 0) {
        Fail("SpareCam_WriteFrame", written);
        FreeLibrary(module);
        CoUninitialize();
        return 7;
    }

    std::vector<uint8_t> dest(nv12.size(), 0);
    uint32_t width = 0;
    uint32_t height = 0;
    uint64_t pts = 0;
    const int readHr = readFrame(dest.data(), static_cast<uint32_t>(dest.size()), &width, &height, &pts);
    printf("SpareCam_ReadFrame(same-process) -> 0x%08X width=%u height=%u pts=%llu\n",
           readHr,
           width,
           height,
           static_cast<unsigned long long>(pts));
    if (readHr != S_OK || width != kWidth || height != kHeight || !FrameMatches(dest.data(), static_cast<uint32_t>(nv12.size()))) {
        printf("FAIL same-process frame round trip\n");
        FreeLibrary(module);
        CoUninitialize();
        return 7;
    }
    printf("OK same-process frame bytes\n");

    wchar_t selfPath[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, selfPath, MAX_PATH)) {
        Fail("GetModuleFileNameW", HRESULT_FROM_WIN32(GetLastError()));
        FreeLibrary(module);
        CoUninitialize();
        return 7;
    }
    const int child = SpawnReadVerify(selfPath, dllPath);
    if (child != 0) {
        printf("FAIL cross-process frame round trip (child=%d)\n", child);
        FreeLibrary(module);
        CoUninitialize();
        return 7;
    }
    printf("OK cross-process frame bytes\n");

    // Direct Frame Server-shaped activation probe (independent of Start).
    IMFActivate* activate = nullptr;
    hr = CoCreateInstance(kSourceClsid, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&activate));
    printf("CoCreateInstance(IMFActivate) -> 0x%08lX\n", static_cast<unsigned long>(hr));
    if (FAILED(hr)) {
        Fail("CoCreateInstance(IMFActivate)", hr);
        FreeLibrary(module);
        CoUninitialize();
        return IsNoInterface(hr) ? 4 : 5;
    }

    IMFMediaSourceEx* sourceEx = nullptr;
    hr = activate->ActivateObject(IID_PPV_ARGS(&sourceEx));
    printf("ActivateObject(IMFMediaSourceEx) -> 0x%08lX\n", static_cast<unsigned long>(hr));
    if (FAILED(hr)) {
        Fail("ActivateObject(IMFMediaSourceEx)", hr);
        activate->Release();
        FreeLibrary(module);
        CoUninitialize();
        return IsNoInterface(hr) ? 4 : 5;
    }
    sourceEx->Shutdown();
    sourceEx->Release();
    activate->ShutdownObject();
    activate->Release();
    printf("OK activate path\n");

    const int started = startCamera();
    const wchar_t* stage = startStage();
    printf("SpareCam_StartVirtualCamera -> 0x%08X stage=%ls\n", started, stage ? stage : L"");
    if (started != 0) {
        Fail("SpareCam_StartVirtualCamera", started);
        stopCamera();
        FreeLibrary(module);
        CoUninitialize();
        if (IsNoInterface(started)) {
            return 4;
        }
        if (started == static_cast<int>(0x80070005L)) {
            printf("HINT Start E_ACCESSDENIED — register from Program Files (Frame Server LocalService must read the DLL)\n");
        }
        return 6;
    }

    printf("OK Start\n");
    stopCamera();
    FreeLibrary(module);
    CoUninitialize();
    return 0;
}
