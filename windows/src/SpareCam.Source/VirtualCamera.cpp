#include "FrameBuffer.h"

#include <mfapi.h>
#include <mfvirtualcamera.h>

namespace {
HANDLE g_thread = nullptr;
HANDLE g_started = nullptr;
HANDLE g_stop = nullptr;
HRESULT g_startHr = E_FAIL;

DWORD WINAPI CameraThread(LPVOID) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool uninit = SUCCEEDED(co);
    MFStartup(MF_VERSION);
    IMFVirtualCamera* camera = nullptr;
    HRESULT hr = MFCreateVirtualCamera(
        MFVirtualCameraType_SoftwareCameraSource,
        MFVirtualCameraLifetime_Session,
        MFVirtualCameraAccess_CurrentUser,
        L"SpareCam",
        L"{6F1C8A24-9B37-4E5D-A1C0-7D2E4B8F91A6}",
        nullptr,
        0,
        &camera);
    if (SUCCEEDED(hr)) {
        hr = camera->Start(nullptr);
    }
    g_startHr = hr;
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
