// Real Teams-shaped path:
//   Process A (publisher): Load DLL, Start virtual camera, WriteFrame loop.
//   Process B (consumer): NO LoadLibrary of SpareCam.Source.dll — only
//   MFEnumDeviceSources + MFCreateDeviceSource(symbolic link) + SourceReader.
// Frame Server must then load the DLL into svchost (session 0). We require
// ProgramData\SpareCam\source.log CreateSample lines with session=0.
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <cstring>
#include <stdio.h>
#include <string>
#include <vector>

#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

namespace {
using CreateFn = int(__cdecl*)();
using WriteFn = int(__cdecl*)(int, int, const uint8_t*, int, int64_t);
using StartFn = int(__cdecl*)();
using StopFn = int(__cdecl*)();
using StageFn = const wchar_t*(__cdecl*)();
using PathFn = const wchar_t*(__cdecl*)();
using RegisterFn = int(__cdecl*)();
using ElevatedFn = int(__cdecl*)();

constexpr int kWidth = 1280;
constexpr int kHeight = 720;
constexpr int kNv12Bytes = kWidth * kHeight * 3 / 2;
// Non-16:9 portrait publish size — MediaSource must Fit (pillarbox) into 1280×720.
constexpr int kPortraitW = 720;
constexpr int kPortraitH = 1280;
constexpr int kPortraitBytes = kPortraitW * kPortraitH * 3 / 2;
constexpr uint8_t kBrightY = 0xC8;

void Fail(const char* stage, HRESULT hr) {
    printf("FAIL %s hr=0x%08lX\n", stage, static_cast<unsigned long>(hr));
}

std::vector<uint8_t> MakeBrightFrame() {
    std::vector<uint8_t> nv12(static_cast<size_t>(kNv12Bytes), 128);
    memset(nv12.data(), kBrightY, static_cast<size_t>(kWidth * kHeight));
    for (int y = 0; y < kHeight; y += 16) {
        for (int x = 0; x < kWidth; x += 16) {
            nv12[static_cast<size_t>(y * kWidth + x)] = 0xF0;
        }
    }
    return nv12;
}

std::vector<uint8_t> MakePortraitBrightFrame() {
    std::vector<uint8_t> nv12(static_cast<size_t>(kPortraitBytes), 128);
    memset(nv12.data(), kBrightY, static_cast<size_t>(kPortraitW * kPortraitH));
    return nv12;
}

double MeanLuma(const uint8_t* nv12, uint32_t width, uint32_t height, uint32_t bytes) {
    const uint32_t yBytes = width * height;
    if (yBytes == 0 || bytes < yBytes) {
        return 0;
    }
    uint64_t sum = 0;
    for (uint32_t i = 0; i < yBytes; ++i) {
        sum += nv12[i];
    }
    return static_cast<double>(sum) / static_cast<double>(yBytes);
}

double MeanLumaCols(const uint8_t* nv12, uint32_t width, uint32_t height, uint32_t x0, uint32_t cols) {
    if (width == 0 || height == 0 || cols == 0 || x0 >= width) {
        return 0;
    }
    uint64_t sum = 0;
    uint64_t n = 0;
    const uint32_t x1 = x0 + cols > width ? width : x0 + cols;
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = x0; x < x1; ++x) {
            sum += nv12[static_cast<size_t>(y) * width + x];
            ++n;
        }
    }
    return n == 0 ? 0.0 : static_cast<double>(sum) / static_cast<double>(n);
}

bool HasArg(int argc, wchar_t** argv, const wchar_t* flag) {
    for (int i = 1; i < argc; ++i) {
        if (wcscmp(argv[i], flag) == 0) {
            return true;
        }
    }
    return false;
}

const wchar_t* DllArg(int argc, wchar_t** argv) {
    for (int i = 1; i < argc; ++i) {
        if (argv[i][0] == L'-') {
            continue;
        }
        return argv[i];
    }
    return L"C:\\Program Files\\SpareCam\\SpareCam.Source.dll";
}

void EnsureLogDir() {
    CreateDirectoryW(L"C:\\ProgramData\\SpareCam", nullptr);
}

bool NameLooksLikeSpareCam(IMFActivate* activate) {
    WCHAR* name = nullptr;
    UINT32 len = 0;
    if (FAILED(activate->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &len)) || !name) {
        return false;
    }
    const bool match = wcsstr(name, L"SpareCam") != nullptr;
    printf("device: %ls\n", name);
    CoTaskMemFree(name);
    return match;
}

HRESULT OpenSpareCamBySymlink(IMFMediaSource** sourceOut) {
    *sourceOut = nullptr;
    IMFAttributes* attrs = nullptr;
    HRESULT hr = MFCreateAttributes(&attrs, 1);
    if (FAILED(hr)) return hr;
    hr = attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    if (FAILED(hr)) {
        attrs->Release();
        return hr;
    }
    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    hr = MFEnumDeviceSources(attrs, &devices, &count);
    attrs->Release();
    if (FAILED(hr)) return hr;

    printf("MFEnumDeviceSources count=%u\n", count);
    HRESULT openHr = MF_E_NOT_FOUND;
    for (UINT32 i = 0; i < count; ++i) {
        if (!NameLooksLikeSpareCam(devices[i])) {
            continue;
        }
        WCHAR* symlink = nullptr;
        UINT32 symlinkLen = 0;
        hr = devices[i]->GetAllocatedString(
            MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK,
            &symlink,
            &symlinkLen);
        if (FAILED(hr) || !symlink) {
            continue;
        }
        printf("symbolic_link: %ls\n", symlink);
        IMFAttributes* bind = nullptr;
        if (SUCCEEDED(MFCreateAttributes(&bind, 2))) {
            bind->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
            bind->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, symlink);
            IMFMediaSource* linked = nullptr;
            openHr = MFCreateDeviceSource(bind, &linked);
            printf("MFCreateDeviceSource(symlink) -> 0x%08lX\n", static_cast<unsigned long>(openHr));
            bind->Release();
            if (SUCCEEDED(openHr) && linked) {
                *sourceOut = linked;
                CoTaskMemFree(symlink);
                break;
            }
        }
        CoTaskMemFree(symlink);
    }
    for (UINT32 i = 0; i < count; ++i) {
        devices[i]->Release();
    }
    CoTaskMemFree(devices);
    return openHr;
}

HRESULT CaptureNonBlack(double* meanOut, int* samplesOut) {
    *meanOut = 0;
    *samplesOut = 0;
    IMFMediaSource* source = nullptr;
    HRESULT hr = OpenSpareCamBySymlink(&source);
    if (FAILED(hr)) {
        Fail("OpenSpareCamBySymlink", hr);
        return hr;
    }

    IMFSourceReader* reader = nullptr;
    hr = MFCreateSourceReaderFromMediaSource(source, nullptr, &reader);
    source->Release();
    if (FAILED(hr)) {
        Fail("MFCreateSourceReaderFromMediaSource", hr);
        return hr;
    }

    const UINT32 sizes[][2] = {{1280, 720}, {1920, 1080}, {640, 480}};
    bool typed = false;
    for (const auto& wh : sizes) {
        IMFMediaType* type = nullptr;
        if (FAILED(MFCreateMediaType(&type))) {
            continue;
        }
        type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        MFSetAttributeSize(type, MF_MT_FRAME_SIZE, wh[0], wh[1]);
        MFSetAttributeRatio(type, MF_MT_FRAME_RATE, 30, 1);
        hr = reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type);
        type->Release();
        if (SUCCEEDED(hr)) {
            printf("SetCurrentMediaType NV12 %ux%u OK\n", wh[0], wh[1]);
            typed = true;
            break;
        }
    }
    if (!typed) {
        Fail("SetCurrentMediaType(NV12)", hr);
        reader->Release();
        return hr;
    }

    double bestMean = 0;
    double bestLeft = 255;
    double bestRight = 255;
    double bestCentre = 0;
    int got = 0;
    for (int attempt = 0; attempt < 150; ++attempt) {
        DWORD streamIndex = 0;
        DWORD flags = 0;
        LONGLONG timestamp = 0;
        IMFSample* sample = nullptr;
        hr = reader->ReadSample(
            (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM,
            0,
            &streamIndex,
            &flags,
            &timestamp,
            &sample);
        if (FAILED(hr) || !sample) {
            Sleep(33);
            continue;
        }
        IMFMediaBuffer* buffer = nullptr;
        if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer)) && buffer) {
            BYTE* data = nullptr;
            DWORD maxLen = 0;
            DWORD curLen = 0;
            if (SUCCEEDED(buffer->Lock(&data, &maxLen, &curLen)) && data && curLen > 0) {
                UINT32 width = kWidth;
                UINT32 height = kHeight;
                IMFMediaType* cur = nullptr;
                if (SUCCEEDED(reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur)) && cur) {
                    MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &width, &height);
                    cur->Release();
                }
                const double mean = MeanLuma(data, width, height, curLen);
                const double left = MeanLumaCols(data, width, height, 0, 40);
                const double right = MeanLumaCols(data, width, height, width > 40 ? width - 40 : 0, 40);
                const double centre = MeanLumaCols(data, width, height, width / 2 - 20, 40);
                printf(
                    "sample#%d meanY=%.1f leftY=%.1f centreY=%.1f rightY=%.1f size=%ux%u bytes=%lu\n",
                    got,
                    mean,
                    left,
                    centre,
                    right,
                    width,
                    height,
                    static_cast<unsigned long>(curLen));
                if (mean > bestMean) {
                    bestMean = mean;
                    bestLeft = left;
                    bestRight = right;
                    bestCentre = centre;
                }
                ++got;
                buffer->Unlock();
            }
            buffer->Release();
        }
        sample->Release();
        if (bestMean >= 40.0 && got >= 3) {
            break;
        }
        Sleep(33);
    }
    reader->Release();
    *meanOut = bestMean;
    *samplesOut = got;
    if (got < 1) {
        return HRESULT_FROM_WIN32(ERROR_NO_DATA);
    }
    if (bestMean < 40.0) {
        return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    }
    // Portrait publish Fit into 16:9 must pillarbox: dark sides, bright centre.
    printf(
        "aspectFitEvidence leftY=%.1f centreY=%.1f rightY=%.1f\n",
        bestLeft,
        bestCentre,
        bestRight);
    if (!(bestLeft < 40.0 && bestRight < 40.0 && bestCentre > 80.0)) {
        printf("FAIL aspect Fit pillarbox not detected (portrait→16:9 should keep side bars)\n");
        return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    }
    printf("OK aspect Fit pillarbox through Frame Server\n");
    return S_OK;
}

std::string ReadFileUtf8(const wchar_t* path) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"rb") != 0 || !f) {
        return {};
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    if (len <= 0) {
        fclose(f);
        return {};
    }
    const long maxRead = 2 * 1024 * 1024;
    if (len > maxRead) {
        fseek(f, -maxRead, SEEK_END);
        len = maxRead;
    } else {
        fseek(f, 0, SEEK_SET);
    }
    std::string data(static_cast<size_t>(len), '\0');
    const size_t n = fread(data.data(), 1, data.size(), f);
    fclose(f);
    data.resize(n);
    return data;
}

bool SourceLogHasFrameServerRead() {
    // Prefer source.log; also accept fs.ok written only from session 0 CreateSample.
    const std::string log = ReadFileUtf8(L"C:\\ProgramData\\SpareCam\\source.log");
    const std::string marker = ReadFileUtf8(L"C:\\ProgramData\\SpareCam\\fs.ok");
    if (!log.empty()) {
        printf("--- source.log tail ---\n");
        const size_t n = log.size();
        const size_t tail = n > 1500 ? n - 1500 : 0;
        fwrite(log.data() + tail, 1, n - tail, stdout);
        printf("\n--- end source.log ---\n");
    } else {
        printf("source.log missing\n");
    }
    if (!marker.empty()) {
        printf("--- fs.ok ---\n%s--- end fs.ok ---\n", marker.c_str());
    }

    const bool hasSession0 =
        log.find("session=0 ") != std::string::npos ||
        marker.find("session=0") != std::string::npos;
    const bool hasCreateSample =
        log.find("CreateSample") != std::string::npos ||
        marker.find("CreateSample") != std::string::npos;
    const bool hasReadOk = log.find("read=0x00000000") != std::string::npos;
    const bool hasGlobalBus =
        log.find("Global\\SpareCam_Frames") != std::string::npos ||
        log.find("bus=Global") != std::string::npos ||
        log.find("FrameBufferEnsureServer OK") != std::string::npos;
    const bool hasCreateSampleOk = hasCreateSample && (hasReadOk || hasGlobalBus || !marker.empty());
    printf(
        "source evidence session0=%d createSample=%d readOk=%d globalBus=%d fsMarker=%d\n",
        hasSession0 ? 1 : 0,
        hasCreateSample ? 1 : 0,
        hasReadOk ? 1 : 0,
        hasGlobalBus ? 1 : 0,
        marker.empty() ? 0 : 1);
    return hasSession0 && hasCreateSampleOk;
}

bool DllLoadedInSvchost() {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) {
        return false;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    PROCESS_INFORMATION pi{};
    wchar_t cmd[] = L"tasklist.exe /m SpareCam.Source.dll /fo csv";
    if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(readPipe);
        CloseHandle(writePipe);
        return false;
    }
    CloseHandle(writePipe);
    WaitForSingleObject(pi.hProcess, 10000);
    std::string out;
    char buf[512];
    DWORD got = 0;
    while (ReadFile(readPipe, buf, sizeof(buf), &got, nullptr) && got > 0) {
        out.append(buf, buf + got);
    }
    CloseHandle(readPipe);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    printf("tasklist /m SpareCam.Source.dll:\n%s\n", out.c_str());
    return out.find("svchost.exe") != std::string::npos || out.find("Svchost.exe") != std::string::npos;
}

int RunConsumeOnly() {
    printf("VCamCaptureE2E mode=consume-only (no SpareCam.Source LoadLibrary)\n");
    EnsureLogDir();
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
        Fail("CoInitializeEx", hr);
        return 2;
    }
    hr = MFStartup(MF_VERSION);
    if (FAILED(hr)) {
        Fail("MFStartup", hr);
        CoUninitialize();
        return 2;
    }

    double mean = 0;
    int samples = 0;
    hr = CaptureNonBlack(&mean, &samples);
    printf("consume capture meanY=%.1f samples=%d hr=0x%08lX\n", mean, samples, static_cast<unsigned long>(hr));
    Sleep(300);
    const bool fsLog = SourceLogHasFrameServerRead();
    const bool fsDll = DllLoadedInSvchost();
    printf("frame_server_log=%d frame_server_dll=%d\n", fsLog ? 1 : 0, fsDll ? 1 : 0);

    MFShutdown();
    CoUninitialize();

    if (FAILED(hr)) {
        Fail("CaptureNonBlack", hr);
        return 7;
    }
    if (!fsLog) {
        printf("FAIL consume-only saw frames but no session-0 CreateSample in source.log\n");
        return 9;
    }
    printf("OK consume-only Frame Server path meanY=%.1f samples=%d svchost=%d\n", mean, samples, fsDll ? 1 : 0);
    return 0;
}

int RunPublish(const wchar_t* dllPath, const wchar_t* readyPath, const wchar_t* stopPath) {
    printf("VCamCaptureE2E mode=publish dll=%ls\n", dllPath);
    EnsureLogDir();
    DeleteFileW(L"C:\\ProgramData\\SpareCam\\source.log");
    DeleteFileW(L"C:\\ProgramData\\SpareCam\\fs.ok");

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
        Fail("CoInitializeEx", hr);
        return 2;
    }
    hr = MFStartup(MF_VERSION);
    if (FAILED(hr)) {
        Fail("MFStartup", hr);
        CoUninitialize();
        return 2;
    }

    HMODULE module = LoadLibraryW(dllPath);
    if (!module) {
        printf("FAIL LoadLibrary err=%lu\n", GetLastError());
        MFShutdown();
        CoUninitialize();
        return 2;
    }

    auto createBuffer = reinterpret_cast<CreateFn>(GetProcAddress(module, "SpareCam_CreateFrameBuffer"));
    auto writeFrame = reinterpret_cast<WriteFn>(GetProcAddress(module, "SpareCam_WriteFrame"));
    auto startCamera = reinterpret_cast<StartFn>(GetProcAddress(module, "SpareCam_StartVirtualCamera"));
    auto stopCamera = reinterpret_cast<StopFn>(GetProcAddress(module, "SpareCam_StopVirtualCamera"));
    auto startStage = reinterpret_cast<StageFn>(GetProcAddress(module, "SpareCam_StartStage"));
    auto bufferPath = reinterpret_cast<PathFn>(GetProcAddress(module, "SpareCam_FrameBufferPath"));
    auto registerServer = reinterpret_cast<RegisterFn>(GetProcAddress(module, "SpareCam_Register"));
    auto isElevated = reinterpret_cast<ElevatedFn>(GetProcAddress(module, "SpareCam_IsElevated"));
    if (!createBuffer || !writeFrame || !startCamera || !stopCamera || !startStage) {
        printf("FAIL missing exports\n");
        FreeLibrary(module);
        MFShutdown();
        CoUninitialize();
        return 2;
    }

    printf("SpareCam_IsElevated -> %d\n", isElevated ? isElevated() : -1);
    if (registerServer) {
        printf("SpareCam_Register -> 0x%08X\n", registerServer());
    }
    // Prefer Start first so Frame Server can create Global\ objects; publisher then opens.
    // CreateFrameBuffer may still succeed on admin/CI (creates Global\ early).
    const int started = startCamera();
    printf("StartVirtualCamera -> 0x%08X stage=%ls\n", started, startStage());
    if (started != 0) {
        Fail("StartVirtualCamera", started);
        stopCamera();
        FreeLibrary(module);
        MFShutdown();
        CoUninitialize();
        if (isElevated && isElevated() == 1 && started == static_cast<int>(0x80004002L)) {
            return 10;
        }
        return 6;
    }
    printf("OK Start\n");

    const int created = createBuffer();
    printf("CreateFrameBuffer -> 0x%08X path=%ls\n", created, bufferPath ? bufferPath() : L"");
    // Non-fatal: Frame Server creates Global\ on stream Start when the consumer attaches.
    // WriteFrame retries OpenFileMapping until the section exists.

    // Signal consumer that the virtual camera is live.
    HANDLE ready = CreateFileW(readyPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (ready != INVALID_HANDLE_VALUE) {
        DWORD w = 0;
        WriteFile(ready, "ready", 5, &w, nullptr);
        CloseHandle(ready);
    }

    // Publish non-16:9 portrait frames so Frame Server Fit (pillarbox) is exercised.
    const auto portrait = MakePortraitBrightFrame();
    int i = 0;
    int writesOk = 0;
    while (GetFileAttributesW(stopPath) == INVALID_FILE_ATTRIBUTES) {
        const int wr = writeFrame(
            kPortraitW,
            kPortraitH,
            portrait.data(),
            static_cast<int>(portrait.size()),
            3000 + i);
        if (wr == 0) {
            ++writesOk;
        }
        ++i;
        Sleep(33);
        if (i > 900) {
            break; // ~30s safety
        }
    }
    printf("publish portrait=%dx%d writesOk=%d attempts=%d\n", kPortraitW, kPortraitH, writesOk, i);

    stopCamera();
    FreeLibrary(module);
    MFShutdown();
    CoUninitialize();
    printf("OK publish stopped after %d frames\n", i);
    return 0;
}

int RunOrchestrator(const wchar_t* selfPath, const wchar_t* dllPath) {
    printf("VCamCaptureE2E mode=orchestrate dll=%ls\n", dllPath);
    EnsureLogDir();
    const wchar_t* readyPath = L"C:\\ProgramData\\SpareCam\\e2e.ready";
    const wchar_t* stopPath = L"C:\\ProgramData\\SpareCam\\e2e.stop";
    DeleteFileW(readyPath);
    DeleteFileW(stopPath);
    DeleteFileW(L"C:\\ProgramData\\SpareCam\\source.log");
    DeleteFileW(L"C:\\ProgramData\\SpareCam\\fs.ok");

    wchar_t publishCmd[1024];
    _snwprintf_s(
        publishCmd,
        _TRUNCATE,
        L"\"%s\" \"%s\" --publish --ready \"%s\" --stop \"%s\"",
        selfPath,
        dllPath,
        readyPath,
        stopPath);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmd(publishCmd, publishCmd + wcslen(publishCmd) + 1);
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        printf("FAIL CreateProcess(publish) err=%lu\n", GetLastError());
        return 2;
    }

    // Wait until publisher signals Start OK.
    bool ready = false;
    for (int i = 0; i < 200; ++i) {
        if (GetFileAttributesW(readyPath) != INVALID_FILE_ATTRIBUTES) {
            ready = true;
            break;
        }
        DWORD code = STILL_ACTIVE;
        GetExitCodeProcess(pi.hProcess, &code);
        if (code != STILL_ACTIVE) {
            printf("FAIL publisher exited early code=%lu\n", code);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return static_cast<int>(code == 0 ? 2 : code);
        }
        Sleep(50);
    }
    if (!ready) {
        printf("FAIL publisher never signaled ready\n");
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 2;
    }
    printf("OK publisher ready — starting consume-only child\n");

    wchar_t consumeCmd[1024];
    _snwprintf_s(consumeCmd, _TRUNCATE, L"\"%s\" --consume-only", selfPath);
    STARTUPINFOW si2{};
    si2.cb = sizeof(si2);
    PROCESS_INFORMATION pi2{};
    std::vector<wchar_t> cmd2(consumeCmd, consumeCmd + wcslen(consumeCmd) + 1);
    if (!CreateProcessW(nullptr, cmd2.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si2, &pi2)) {
        printf("FAIL CreateProcess(consume) err=%lu\n", GetLastError());
        HANDLE stop = CreateFileW(stopPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (stop != INVALID_HANDLE_VALUE) CloseHandle(stop);
        WaitForSingleObject(pi.hProcess, 10000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 2;
    }

    WaitForSingleObject(pi2.hProcess, 60000);
    DWORD consumeCode = 1;
    GetExitCodeProcess(pi2.hProcess, &consumeCode);
    CloseHandle(pi2.hThread);
    CloseHandle(pi2.hProcess);
    printf("consume-only exit=%lu\n", consumeCode);

    HANDLE stop = CreateFileW(stopPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (stop != INVALID_HANDLE_VALUE) {
        CloseHandle(stop);
    }
    WaitForSingleObject(pi.hProcess, 15000);
    DWORD publishCode = 1;
    GetExitCodeProcess(pi.hProcess, &publishCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    printf("publish exit=%lu\n", publishCode);

    if (consumeCode != 0) {
        return static_cast<int>(consumeCode);
    }
    printf("OK orchestrated Frame Server E2E\n");
    return 0;
}
}

int wmain(int argc, wchar_t** argv) {
    if (HasArg(argc, argv, L"--consume-only")) {
        return RunConsumeOnly();
    }

    wchar_t selfPath[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, selfPath, MAX_PATH)) {
        return 2;
    }
    const wchar_t* dllPath = DllArg(argc, argv);

    if (HasArg(argc, argv, L"--publish")) {
        const wchar_t* ready = L"C:\\ProgramData\\SpareCam\\e2e.ready";
        const wchar_t* stop = L"C:\\ProgramData\\SpareCam\\e2e.stop";
        for (int i = 1; i + 1 < argc; ++i) {
            if (wcscmp(argv[i], L"--ready") == 0) ready = argv[i + 1];
            if (wcscmp(argv[i], L"--stop") == 0) stop = argv[i + 1];
        }
        return RunPublish(dllPath, ready, stop);
    }

    return RunOrchestrator(selfPath, dllPath);
}
