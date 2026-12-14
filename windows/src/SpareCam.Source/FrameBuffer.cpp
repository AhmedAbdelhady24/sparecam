#include "FrameBuffer.h"

#include <cstring>

namespace {
HANDLE g_mapping = nullptr;
HANDLE g_mutex = nullptr;
FrameHeader* g_view = nullptr;

HANDLE CreateEveryoneMutex() {
    SECURITY_DESCRIPTOR sd;
    InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(&sd, TRUE, nullptr, FALSE);
    SECURITY_ATTRIBUTES sa{sizeof(sa), &sd, FALSE};
    return CreateMutexW(&sa, FALSE, L"Local\\SpareCamFrameMutex");
}
}

HRESULT FrameBufferEnsure() {
    if (g_view) {
        return S_OK;
    }
    SECURITY_DESCRIPTOR sd;
    InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(&sd, TRUE, nullptr, FALSE);
    SECURITY_ATTRIBUTES sa{sizeof(sa), &sd, FALSE};
    g_mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, kFrameBytes, L"Local\\SpareCamFrame");
    if (!g_mapping) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    const DWORD mapStatus = GetLastError();
    g_view = static_cast<FrameHeader*>(MapViewOfFile(g_mapping, FILE_MAP_ALL_ACCESS, 0, 0, kFrameBytes));
    if (!g_view) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    g_mutex = CreateEveryoneMutex();
    if (mapStatus != ERROR_ALREADY_EXISTS) {
        ZeroMemory(g_view, sizeof(FrameHeader));
    }
    return S_OK;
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
    if (g_mutex) {
        WaitForSingleObject(g_mutex, 200);
    }
    auto* pixels = reinterpret_cast<uint8_t*>(g_view) + sizeof(FrameHeader);
    memcpy(pixels, nv12, static_cast<size_t>(size));
    g_view->width = static_cast<uint32_t>(width);
    g_view->height = static_cast<uint32_t>(height);
    g_view->stride = static_cast<uint32_t>(width);
    g_view->ptsUs = static_cast<uint64_t>(ptsUs);
    g_view->payloadBytes = static_cast<uint32_t>(size);
    g_view->frameIndex += 1;
    g_view->flags = kFrameFlagActive;
    g_view->magic = kFrameMagic;
    if (g_mutex) {
        ReleaseMutex(g_mutex);
    }
    return S_OK;
}

HRESULT FrameBufferRead(uint8_t* dest, uint32_t destBytes, uint32_t* width, uint32_t* height, uint64_t* ptsUs) {
    HRESULT hr = FrameBufferEnsure();
    if (FAILED(hr)) {
        return hr;
    }
    if (g_mutex) {
        WaitForSingleObject(g_mutex, 50);
    }
    const bool active = g_view->magic == kFrameMagic && (g_view->flags & kFrameFlagActive) != 0 && g_view->payloadBytes > 0;
    uint32_t w = 0;
    uint32_t h = 0;
    uint64_t pts = 0;
    uint32_t bytes = 0;
    if (active) {
        w = g_view->width;
        h = g_view->height;
        pts = g_view->ptsUs;
        bytes = g_view->payloadBytes;
        if (bytes <= destBytes && bytes + sizeof(FrameHeader) <= kFrameBytes) {
            memcpy(dest, reinterpret_cast<uint8_t*>(g_view) + sizeof(FrameHeader), bytes);
        } else {
            bytes = 0;
        }
    }
    if (g_mutex) {
        ReleaseMutex(g_mutex);
    }
    if (!active || bytes == 0) {
        return S_FALSE;
    }
    *width = w;
    *height = h;
    *ptsUs = pts;
    return S_OK;
}
