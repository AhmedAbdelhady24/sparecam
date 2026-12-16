// Installed-setup end-to-end through the virtual-camera device path Teams uses:
// MFEnumDeviceSources → symbolic-link activate → SourceReader samples.
// Also require ProgramData\SpareCam\source.log evidence that CreateSample ran in
// session 0 (Frame Server / Local Service), not only in this process.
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
constexpr uint8_t kBrightY = 0xC8;

struct PublishState {
    WriteFn write = nullptr;
    volatile LONG stop = 0;
};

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

DWORD WINAPI PublishThread(LPVOID param) {
    auto* state = static_cast<PublishState*>(param);
    const auto bright = MakeBrightFrame();
    int i = 0;
    while (InterlockedCompareExchange(&state->stop, 0, 0) == 0) {
        state->write(kWidth, kHeight, bright.data(), static_cast<int>(bright.size()), 2000 + i);
        ++i;
        Sleep(33);
    }
    return 0;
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

HRESULT OpenSpareCamSource(IMFMediaSource** sourceOut, std::wstring* symlinkOut) {
    *sourceOut = nullptr;
    if (symlinkOut) {
        symlinkOut->clear();
    }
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
        if (SUCCEEDED(devices[i]->GetAllocatedString(
                MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK,
                &symlink,
                &symlinkLen)) &&
            symlink) {
            printf("symbolic_link: %ls\n", symlink);
            if (symlinkOut) {
                *symlinkOut = symlink;
            }

            // Activate the same way Camera/Teams do: by device symbolic link.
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

        // Fallback: ActivateObject on the enumerated activate.
        IMFMediaSource* source = nullptr;
        openHr = devices[i]->ActivateObject(IID_PPV_ARGS(&source));
        printf("ActivateObject(SpareCam) -> 0x%08lX\n", static_cast<unsigned long>(openHr));
        if (SUCCEEDED(openHr)) {
            *sourceOut = source;
            break;
        }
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
    std::wstring symlink;
    IMFMediaSource* source = nullptr;
    HRESULT hr = OpenSpareCamSource(&source, &symlink);
    if (FAILED(hr)) {
        Fail("OpenSpareCamSource", hr);
        return hr;
    }
    if (symlink.empty()) {
        printf("WARN no symbolic link attribute on SpareCam activate\n");
    }

    IMFSourceReader* reader = nullptr;
    hr = MFCreateSourceReaderFromMediaSource(source, nullptr, &reader);
    source->Release();
    if (FAILED(hr)) {
        Fail("MFCreateSourceReaderFromMediaSource", hr);
        return hr;
    }

    // Prefer 720p then 1080p — Teams often negotiates one of these.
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
        printf("SetCurrentMediaType NV12 %ux%u -> 0x%08lX\n", wh[0], wh[1], static_cast<unsigned long>(hr));
    }
    if (!typed) {
        Fail("SetCurrentMediaType(NV12)", hr);
        reader->Release();
        return hr;
    }

    double bestMean = 0;
    int got = 0;
    for (int attempt = 0; attempt < 120; ++attempt) {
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
                printf("sample#%d meanY=%.1f size=%ux%u bytes=%lu\n",
                       got,
                       mean,
                       width,
                       height,
                       static_cast<unsigned long>(curLen));
                if (mean > bestMean) {
                    bestMean = mean;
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
    return S_OK;
}

void TruncateSourceLog() {
    CreateDirectoryW(L"C:\\ProgramData\\SpareCam", nullptr);
    FILE* f = nullptr;
    if (_wfopen_s(&f, L"C:\\ProgramData\\SpareCam\\source.log", L"wb") == 0 && f) {
        fclose(f);
    }
}

bool SourceLogHasFrameServerRead() {
    // Frame Server runs CreateSample in session 0 as Local Service.
    FILE* f = nullptr;
    if (_wfopen_s(&f, L"C:\\ProgramData\\SpareCam\\source.log", L"rb") != 0 || !f) {
        printf("FAIL source.log missing — Frame Server / app never logged\n");
        return false;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    if (len <= 0) {
        fclose(f);
        printf("FAIL source.log empty\n");
        return false;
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

    const bool hasSession0 = data.find("session=0 ") != std::string::npos;
    const bool hasCreateSampleOk =
        data.find("CreateSample") != std::string::npos &&
        data.find("read=0x00000000") != std::string::npos;
    const bool hasLocalService =
        data.find("LOCAL SERVICE") != std::string::npos ||
        data.find("LocalService") != std::string::npos ||
        data.find("user=SERVICE") != std::string::npos;

    printf(
        "source.log evidence session0=%d createSampleOk=%d localServiceUser=%d bytes=%zu\n",
        hasSession0 ? 1 : 0,
        hasCreateSampleOk ? 1 : 0,
        hasLocalService ? 1 : 0,
        n);

    // Session 0 CreateSample with a successful frame read is the Frame Server path.
    if (!hasSession0 || !hasCreateSampleOk) {
        printf("FAIL no Frame Server CreateSample evidence in source.log\n");
        return false;
    }
    return true;
}

bool DllLoadedInSvchost() {
    // tasklist /m lists processes that loaded the module (needs admin for services).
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
    const bool svchost = out.find("svchost.exe") != std::string::npos ||
                         out.find("Svchost.exe") != std::string::npos;
    if (!svchost) {
        printf("WARN SpareCam.Source.dll not listed under svchost (may need elevation for tasklist)\n");
    }
    return svchost;
}
}

int wmain(int argc, wchar_t** argv) {
    const wchar_t* dllPath = argc > 1 ? argv[1] : L"C:\\Program Files\\SpareCam\\SpareCam.Source.dll";
    printf("VCamCaptureE2E dll=%ls\n", dllPath);
    printf("elevated_token_hint: run this both elevated and as a normal user\n");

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

    const int elevated = isElevated ? isElevated() : -1;
    printf("SpareCam_IsElevated -> %d\n", elevated);
    TruncateSourceLog();

    if (registerServer) {
        const int reg = registerServer();
        printf("SpareCam_Register -> 0x%08X\n", reg);
    }

    const int created = createBuffer();
    const wchar_t* path = bufferPath ? bufferPath() : L"";
    printf("CreateFrameBuffer -> 0x%08X path=%ls\n", created, path ? path : L"");
    if (created != 0) {
        Fail("CreateFrameBuffer", created);
        FreeLibrary(module);
        MFShutdown();
        CoUninitialize();
        return 3;
    }

    const int started = startCamera();
    const wchar_t* stage = startStage();
    printf("StartVirtualCamera -> 0x%08X stage=%ls\n", started, stage ? stage : L"");
    if (started != 0) {
        Fail("StartVirtualCamera", started);
        stopCamera();
        FreeLibrary(module);
        MFShutdown();
        CoUninitialize();
        if (elevated == 1 && started == static_cast<int>(0x80004002L)) {
            printf("NOTE elevated Start E_NOINTERFACE — expected; unelevated E2E must still pass\n");
            return 10;
        }
        return 6;
    }
    printf("OK Start\n");

    PublishState pub{};
    pub.write = writeFrame;
    HANDLE publisher = CreateThread(nullptr, 0, PublishThread, &pub, 0, nullptr);

    double mean = 0;
    int samples = 0;
    hr = CaptureNonBlack(&mean, &samples);
    printf("capture meanY=%.1f samples=%d hr=0x%08lX\n", mean, samples, static_cast<unsigned long>(hr));

    // Give Frame Server a moment to log CreateSample, then prove session-0 path.
    Sleep(500);
    const bool fsLog = SourceLogHasFrameServerRead();
    const bool fsDll = DllLoadedInSvchost();
    printf("frame_server_log=%d frame_server_dll=%d\n", fsLog ? 1 : 0, fsDll ? 1 : 0);

    InterlockedExchange(&pub.stop, 1);
    if (publisher) {
        WaitForSingleObject(publisher, 5000);
        CloseHandle(publisher);
    }
    stopCamera();
    FreeLibrary(module);
    MFShutdown();
    CoUninitialize();

    if (FAILED(hr)) {
        Fail("CaptureNonBlack", hr);
        return 7;
    }
    if (!fsLog) {
        // Non-black samples alone are not enough — they may come from in-process Activate.
        return 9;
    }
    printf("OK installed MF capture via device symlink + Frame Server log meanY=%.1f samples=%d\n", mean, samples);
    return 0;
}
