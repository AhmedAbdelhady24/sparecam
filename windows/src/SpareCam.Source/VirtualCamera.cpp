#include "FrameBuffer.h"
#include "MediaSource.h"
#include "SourceLog.h"

#include <ks.h>
#include <ksproxy.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfvirtualcamera.h>
#include <sddl.h>
#include <vector>

namespace {
HANDLE g_thread = nullptr;
HANDLE g_started = nullptr;
HANDLE g_stop = nullptr;
HRESULT g_startHr = E_FAIL;
wchar_t g_startStage[96] = L"";
wchar_t g_userSid[256] = L"";

const wchar_t* kCameraName = L"SpareCam";
const wchar_t* kSourceId = L"{6F1C8A24-9B37-4E5D-A1C0-7D2E4B8F91A6}";

void SetStage(const wchar_t* stage) {
    wcsncpy_s(g_startStage, stage, _TRUNCATE);
}

bool CaptureCurrentUserSid() {
    g_userSid[0] = L'\0';
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    DWORD needed = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    std::vector<uint8_t> buf(needed ? needed : 1);
    const BOOL ok = GetTokenInformation(token, TokenUser, buf.data(), static_cast<DWORD>(buf.size()), &needed);
    CloseHandle(token);
    if (!ok) {
        return false;
    }
    auto* user = reinterpret_cast<TOKEN_USER*>(buf.data());
    LPWSTR sidStr = nullptr;
    if (!ConvertSidToStringSidW(user->User.Sid, &sidStr) || !sidStr) {
        return false;
    }
    wcsncpy_s(g_userSid, sidStr, _TRUNCATE);
    LocalFree(sidStr);
    FrameBufferSetUserSid(g_userSid);
    // Persist SID so Frame Server can name Global\ objects even if attributes don't transfer.
    SECURITY_DESCRIPTOR sd;
    InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(&sd, TRUE, nullptr, FALSE);
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = &sd;
    CreateDirectoryW(L"C:\\ProgramData\\SpareCam", &sa);
    HANDLE file = CreateFileW(
        L"C:\\ProgramData\\SpareCam\\owner.sid",
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &sa,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        const DWORD bytes = static_cast<DWORD>((wcslen(g_userSid) + 1) * sizeof(wchar_t));
        WriteFile(file, g_userSid, bytes, &written, nullptr);
        CloseHandle(file);
    }
    return g_userSid[0] != L'\0';
}

bool ProcessIsElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    const BOOL ok = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
    CloseHandle(token);
    return ok && elevation.TokenIsElevated != 0;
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

HRESULT CreateAndStartCamera(IMFVirtualCamera** cameraOut) {
    *cameraOut = nullptr;

    // Drop any prior session camera with the same parameters so an elevated re-register
    // does not fight a leftover CurrentUser instance from a normal-user launch.
    IMFVirtualCamera* existing = nullptr;
    if (SUCCEEDED(MFCreateVirtualCamera(
            MFVirtualCameraType_SoftwareCameraSource,
            MFVirtualCameraLifetime_Session,
            MFVirtualCameraAccess_CurrentUser,
            kCameraName,
            kSourceId,
            nullptr,
            0,
            &existing)) &&
        existing) {
        existing->Stop();
        existing->Remove();
        existing->Shutdown();
        existing->Release();
    }

    CaptureCurrentUserSid();

    SetStage(L"MFCreateVirtualCamera");
    IMFVirtualCamera* camera = nullptr;
    HRESULT hr = MFCreateVirtualCamera(
        MFVirtualCameraType_SoftwareCameraSource,
        MFVirtualCameraLifetime_Session,
        MFVirtualCameraAccess_CurrentUser,
        kCameraName,
        kSourceId,
        nullptr,
        0,
        &camera);
    if (FAILED(hr)) {
        return hr;
    }

    // Pass owning user SID into Frame Server via camera attributes (activate CopyAllItems).
    if (g_userSid[0]) {
        camera->SetString(SpareCamUserSidAttribute(), g_userSid);
        SourceLog("IMFVirtualCamera SID=%ls", g_userSid);
    }

    // Software-only source: do not request associated physical camera sources.
    SetStage(L"IMFVirtualCamera::Start");
    hr = camera->Start(nullptr);
    if (FAILED(hr)) {
        // Elevated "Run as administrator" uses a different filtered token. Frame Server
        // often returns E_NOINTERFACE from Start for CurrentUser cameras created elevated
        // even though in-process Activate works. Caller should re-register then relaunch
        // without elevation.
        if (ProcessIsElevated() && hr == static_cast<HRESULT>(0x80004002L)) {
            SetStage(L"IMFVirtualCamera::Start (elevated; relaunch without admin)");
        }
        camera->Shutdown();
        camera->Release();
        return hr;
    }
    *cameraOut = camera;
    return S_OK;
}

DWORD WINAPI CameraThread(LPVOID) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool uninit = SUCCEEDED(co);
    MFStartup(MF_VERSION);

    HRESULT hr = ValidateSourceActivation();
    IMFVirtualCamera* camera = nullptr;
    if (SUCCEEDED(hr)) {
        hr = CreateAndStartCamera(&camera);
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
    }
    MFShutdown();
    if (uninit) {
        CoUninitialize();
    }
    return 0;
}
}

extern "C" __declspec(dllexport) int SpareCam_CreateFrameBuffer() {
    CaptureCurrentUserSid();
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
