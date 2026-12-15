#include "FrameBuffer.h"
#include "MediaSource.h"

#include <ks.h>
#include <ksproxy.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfvirtualcamera.h>

namespace {
HANDLE g_thread = nullptr;
HANDLE g_started = nullptr;
HANDLE g_stop = nullptr;
HRESULT g_startHr = E_FAIL;
wchar_t g_startStage[96] = L"";

void SetStage(const wchar_t* stage) {
    wcsncpy_s(g_startStage, stage, _TRUNCATE);
}

HRESULT ValidateSourceActivation() {
    // Mirror Frame Server: CoCreate IMFActivate, then ActivateObject(IMFMediaSourceEx).
    SetStage(L"CoCreateInstance(IMFActivate)");
    IMFActivate* activate = nullptr;
    HRESULT hr = CoCreateInstance(
        SpareCamSourceClsid(),
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&activate));
    if (FAILED(hr)) {
        return hr;
    }

    SetStage(L"IMFActivate::ActivateObject(IMFMediaSourceEx)");
    IMFMediaSourceEx* sourceEx = nullptr;
    hr = activate->ActivateObject(IID_PPV_ARGS(&sourceEx));
    if (FAILED(hr)) {
        activate->Release();
        return hr;
    }

    SetStage(L"QI(IMFGetService)");
    IMFGetService* getService = nullptr;
    hr = sourceEx->QueryInterface(IID_PPV_ARGS(&getService));
    if (FAILED(hr)) {
        sourceEx->Shutdown();
        sourceEx->Release();
        activate->Release();
        return hr;
    }
    getService->Release();

    SetStage(L"QI(IKsControl)");
    IKsControl* ks = nullptr;
    hr = sourceEx->QueryInterface(__uuidof(IKsControl), reinterpret_cast<void**>(&ks));
    if (FAILED(hr)) {
        sourceEx->Shutdown();
        sourceEx->Release();
        activate->Release();
        return hr;
    }
    ks->Release();

    SetStage(L"QI(IMFSampleAllocatorControl)");
    IMFSampleAllocatorControl* allocator = nullptr;
    hr = sourceEx->QueryInterface(IID_PPV_ARGS(&allocator));
    if (FAILED(hr)) {
        sourceEx->Shutdown();
        sourceEx->Release();
        activate->Release();
        return hr;
    }
    allocator->Release();

    SetStage(L"CreatePresentationDescriptor");
    IMFPresentationDescriptor* presentation = nullptr;
    hr = sourceEx->CreatePresentationDescriptor(&presentation);
    if (SUCCEEDED(hr) && presentation) {
        presentation->Release();
    }
    sourceEx->Shutdown();
    sourceEx->Release();
    activate->ShutdownObject();
    activate->Release();
    return hr;
}

DWORD WINAPI CameraThread(LPVOID) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool uninit = SUCCEEDED(co);
    MFStartup(MF_VERSION);

    HRESULT hr = ValidateSourceActivation();
    IMFVirtualCamera* camera = nullptr;
    if (SUCCEEDED(hr)) {
        SetStage(L"MFCreateVirtualCamera");
        hr = MFCreateVirtualCamera(
            MFVirtualCameraType_SoftwareCameraSource,
            MFVirtualCameraLifetime_Session,
            MFVirtualCameraAccess_CurrentUser,
            L"SpareCam",
            L"{6F1C8A24-9B37-4E5D-A1C0-7D2E4B8F91A6}",
            nullptr,
            0,
            &camera);
    }
    if (SUCCEEDED(hr)) {
        // Software-only source: do not request associated physical camera sources.
        SetStage(L"IMFVirtualCamera::Start");
        hr = camera->Start(nullptr);
    }
    g_startHr = hr;
    if (SUCCEEDED(hr)) {
        SetStage(L"started");
    }
    SetEvent(g_started);
    if (SUCCEEDED(hr)) {
        WaitForSingleObject(g_stop, INFINITE);
        camera->Stop();
        camera->Shutdown();
        camera->Release();
    } else if (camera) {
        camera->Release();
    }
    MFShutdown();
    if (uninit) {
        CoUninitialize();
    }
    return 0;
}
}

extern "C" __declspec(dllexport) int SpareCam_CreateFrameBuffer() {
    return FrameBufferEnsure();
}

extern "C" __declspec(dllexport) int SpareCam_WriteFrame(int width, int height, const uint8_t* nv12, int size, int64_t ptsUs) {
    return FrameBufferWrite(width, height, nv12, size, ptsUs);
}

extern "C" __declspec(dllexport) int SpareCam_ReadFrame(
    uint8_t* dest,
    uint32_t destBytes,
    uint32_t* width,
    uint32_t* height,
    uint64_t* ptsUs) {
    return FrameBufferRead(dest, destBytes, width, height, ptsUs);
}

extern "C" __declspec(dllexport) int SpareCam_FrameBufferIsLocalFallback() {
    return FrameBufferUsedLocalFallback() ? 1 : 0;
}

extern "C" __declspec(dllexport) const wchar_t* SpareCam_FrameBufferPath() {
    return FrameBufferMappedPath();
}

extern "C" __declspec(dllexport) int SpareCam_StartVirtualCamera() {
    if (g_thread) {
        return g_startHr;
    }
    g_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_thread = CreateThread(nullptr, 0, CameraThread, nullptr, 0, nullptr);
    if (!g_thread) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    WaitForSingleObject(g_started, 8000);
    return g_startHr;
}

extern "C" __declspec(dllexport) const wchar_t* SpareCam_StartStage() {
    return g_startStage;
}

extern "C" __declspec(dllexport) int SpareCam_StopVirtualCamera() {
    if (!g_thread) {
        return S_OK;
    }
    SetEvent(g_stop);
    WaitForSingleObject(g_thread, 8000);
    CloseHandle(g_thread);
    CloseHandle(g_started);
    CloseHandle(g_stop);
    g_thread = nullptr;
    g_started = nullptr;
    g_stop = nullptr;
    return S_OK;
}
