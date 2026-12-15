// Installed-setup end-to-end: start SpareCam virtual camera, publish bright NV12,
// then capture samples through Media Foundation (Frame Server path) and require
// non-black luma. This is the real consumer test Teams/Camera exercise.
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
const CLSID kSourceClsid = {0x6F1C8A24, 0x9B37, 0x4E5D, {0xA1, 0xC0, 0x7D, 0x2E, 0x4B, 0x8F, 0x91, 0xA6}};

using CreateFn = int(__cdecl*)();
using WriteFn = int(__cdecl*)(int, int, const uint8_t*, int, int64_t);
using StartFn = int(__cdecl*)();
using StopFn = int(__cdecl*)();
using StageFn = const wchar_t*(__cdecl*)();
using PathFn = const wchar_t*(__cdecl*)();
using RegisterFn = int(__cdecl*)();
using ElevatedFn = int(__cdecl*)();

constexpr int kWidth = 320;
constexpr int kHeight = 240;
constexpr int kNv12Bytes = kWidth * kHeight * 3 / 2;
constexpr uint8_t kBrightY = 0xC8;

void Fail(const char* stage, HRESULT hr) {
    printf("FAIL %s hr=0x%08lX\n", stage, static_cast<unsigned long>(hr));
}

std::vector<uint8_t> MakeBrightFrame() {
    std::vector<uint8_t> nv12(static_cast<size_t>(kNv12Bytes), 128);
    memset(nv12.data(), kBrightY, static_cast<size_t>(kWidth * kHeight));
    // Checker so scaling bugs still leave measurable luma.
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

HRESULT OpenSpareCamSource(IMFMediaSource** sourceOut) {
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
    IMFMediaSource* source = nullptr;
    HRESULT hr = OpenSpareCamSource(&source);
    if (FAILED(hr)) {
        Fail("OpenSpareCamSource", hr);
        return hr;
    }

    IMFSourceReader* reader = nullptr;
    hr = MFCreateSourceReaderFromMediaSource(source, nullptr, &reader);
    source->Release();
    if (FAILED(hr)) {
        Fail("MFCreateSourceReaderFromMediaSource", hr);
        return hr;
    }

    IMFMediaType* type = nullptr;
    hr = MFCreateMediaType(&type);
    if (SUCCEEDED(hr)) {
        type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        hr = reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type);
        type->Release();
    }
    if (FAILED(hr)) {
        Fail("SetCurrentMediaType(NV12)", hr);
        reader->Release();
        return hr;
    }

    double bestMean = 0;
    int got = 0;
    for (int attempt = 0; attempt < 90; ++attempt) {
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
        if (FAILED(hr)) {
            printf("ReadSample -> 0x%08lX flags=0x%08lX\n", static_cast<unsigned long>(hr), flags);
            Sleep(33);
            continue;
        }
        if (!sample) {
            Sleep(33);
            continue;
        }
        IMFMediaBuffer* buffer = nullptr;
        if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer)) && buffer) {
            BYTE* data = nullptr;
            DWORD maxLen = 0;
            DWORD curLen = 0;
            if (SUCCEEDED(buffer->Lock(&data, &maxLen, &curLen)) && data && curLen > 0) {
                // Assume reader negotiated close to our publish size; use headerless NV12 luma.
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
        // Black NV12 is Y≈0; our publisher writes Y≈0xC8.
        return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    }
    return S_OK;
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

    // Elevated Start is known-broken for CurrentUser cameras; the app relaunches unelevated.
    // In CI we still attempt Start when elevated and accept a documented skip only if the
    // unelevated run already proved capture — but this binary itself must pass unelevated.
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
            return 10; // distinct code for elevated-expected failure
        }
        return 6;
    }
    printf("OK Start\n");

    const auto bright = MakeBrightFrame();
    for (int i = 0; i < 45; ++i) {
        const int written = writeFrame(kWidth, kHeight, bright.data(), static_cast<int>(bright.size()), 1000 + i);
        if (written != 0) {
            printf("WriteFrame #%d -> 0x%08X\n", i, written);
        }
        Sleep(33);
    }

    double mean = 0;
    int samples = 0;
    hr = CaptureNonBlack(&mean, &samples);
    printf("capture meanY=%.1f samples=%d hr=0x%08lX\n", mean, samples, static_cast<unsigned long>(hr));

    stopCamera();
    FreeLibrary(module);
    MFShutdown();
    CoUninitialize();

    if (FAILED(hr)) {
        Fail("CaptureNonBlack", hr);
        return 7;
    }
    printf("OK installed MF capture non-black meanY=%.1f samples=%d\n", mean, samples);
    return 0;
}
