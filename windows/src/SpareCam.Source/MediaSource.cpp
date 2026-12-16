#include "MediaSource.h"

#include "FrameBuffer.h"
#include "SourceLog.h"

#include <ks.h>
#include <ksmedia.h>
#include <ksproxy.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mmsystem.h>
#include <new>
#include <vector>

#ifndef MAKEFOURCC
#define MAKEFOURCC(ch0, ch1, ch2, ch3) \
    ((DWORD)(BYTE)(ch0) | ((DWORD)(BYTE)(ch1) << 8) | ((DWORD)(BYTE)(ch2) << 16) | ((DWORD)(BYTE)(ch3) << 24))
#endif

// Some CI SDKs ship IMFSampleAllocatorControl without the usage enum symbols.
#ifndef MFSampleAllocatorUsage_DoesNotNeedAllocator
enum SpareCamSampleAllocatorUsage {
    SpareCamSampleAllocatorUsage_UsesProvidedAllocator = 0,
    SpareCamSampleAllocatorUsage_UsesCustomAllocator = 1,
    SpareCamSampleAllocatorUsage_DoesNotNeedAllocator = 2
};
#define MFSampleAllocatorUsage_DoesNotNeedAllocator \
    static_cast<MFSampleAllocatorUsage>(SpareCamSampleAllocatorUsage_DoesNotNeedAllocator)
#endif

namespace {
const GUID kSourceClsid = {0x6F1C8A24, 0x9B37, 0x4E5D, {0xA1, 0xC0, 0x7D, 0x2E, 0x4B, 0x8F, 0x91, 0xA6}};
// STATIC_PINNAME_VIDEO_CAPTURE from ksmedia.h — avoid initguid duplicate GUID links.
const GUID kPinNameVideoCapture = {0xFB6C4281, 0x0353, 0x11D1, {0x90, 0x5F, 0x00, 0x00, 0xC0, 0xCC, 0x16, 0xBA}};

long g_locks = 0;

void FillBlackNv12(uint8_t* dst, uint32_t w, uint32_t h);

// Aspect-preserving Fit into dw×dh with black bars (never stretch). Even UV alignment.
void ScaleOrCopyNv12(const uint8_t* src, uint32_t sw, uint32_t sh, uint8_t* dst, uint32_t dw, uint32_t dh) {
    if (sw == 0 || sh == 0 || dw == 0 || dh == 0) {
        return;
    }
    if (sw == dw && sh == dh) {
        memcpy(dst, src, static_cast<size_t>(dw) * dh * 3 / 2);
        return;
    }

    FillBlackNv12(dst, dw, dh);

    // scale = min(dw/sw, dh/sh); integer via comparing cross-products.
    uint32_t scaledW = dw;
    uint32_t scaledH = (sh * dw) / sw;
    if (scaledH > dh) {
        scaledH = dh;
        scaledW = (sw * dh) / sh;
    }
    scaledW &= ~1u;
    scaledH &= ~1u;
    if (scaledW < 2 || scaledH < 2) {
        return;
    }
    if (scaledW > dw) {
        scaledW = dw & ~1u;
    }
    if (scaledH > dh) {
        scaledH = dh & ~1u;
    }

    const uint32_t ox = ((dw - scaledW) / 2) & ~1u;
    const uint32_t oy = ((dh - scaledH) / 2) & ~1u;

    for (uint32_t y = 0; y < scaledH; ++y) {
        const uint32_t sy = y * sh / scaledH;
        uint8_t* dstRow = dst + static_cast<size_t>(oy + y) * dw + ox;
        const uint8_t* srcRow = src + static_cast<size_t>(sy) * sw;
        for (uint32_t x = 0; x < scaledW; ++x) {
            dstRow[x] = srcRow[x * sw / scaledW];
        }
    }

    const uint8_t* srcUv = src + static_cast<size_t>(sw) * sh;
    uint8_t* dstUv = dst + static_cast<size_t>(dw) * dh;
    const uint32_t scw = sw / 2;
    const uint32_t sch = sh / 2;
    const uint32_t dcw = scaledW / 2;
    const uint32_t dch = scaledH / 2;
    if (scw == 0 || sch == 0 || dcw == 0 || dch == 0) {
        return;
    }
    const uint32_t uvOx = ox / 2;
    const uint32_t uvOy = oy / 2;
    for (uint32_t y = 0; y < dch; ++y) {
        const uint32_t sy = y * sch / dch;
        uint8_t* dstRow = dstUv + (static_cast<size_t>(uvOy + y) * (dw / 2) + uvOx) * 2;
        const uint8_t* srcRow = srcUv + static_cast<size_t>(sy) * scw * 2;
        for (uint32_t x = 0; x < dcw; ++x) {
            const uint32_t sx = x * scw / dcw;
            dstRow[x * 2] = srcRow[sx * 2];
            dstRow[x * 2 + 1] = srcRow[sx * 2 + 1];
        }
    }
}

void FillBlackNv12(uint8_t* dst, uint32_t w, uint32_t h) {
    const size_t yBytes = static_cast<size_t>(w) * h;
    memset(dst, 0, yBytes);
    memset(dst + yBytes, 128, yBytes / 2);
}

HRESULT CreateVideoType(UINT32 width, UINT32 height, REFGUID subtype, UINT32 sampleSize, INT32 stride, IMFMediaType** typeOut) {
    IMFMediaType* type = nullptr;
    HRESULT hr = MFCreateMediaType(&type);
    if (FAILED(hr)) {
        return hr;
    }
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID(MF_MT_SUBTYPE, subtype);
    MFSetAttributeSize(type, MF_MT_FRAME_SIZE, width, height);
    MFSetAttributeRatio(type, MF_MT_FRAME_RATE, 30, 1);
    MFSetAttributeRatio(type, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    type->SetUINT32(MF_MT_DEFAULT_STRIDE, static_cast<UINT32>(stride));
    type->SetUINT32(MF_MT_SAMPLE_SIZE, sampleSize);
    type->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE);
    type->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
    *typeOut = type;
    return S_OK;
}

HRESULT CreateNv12Type(UINT32 width, UINT32 height, IMFMediaType** typeOut) {
    return CreateVideoType(width, height, MFVideoFormat_NV12, width * height * 3 / 2, static_cast<INT32>(width), typeOut);
}

HRESULT CreateYuy2Type(UINT32 width, UINT32 height, IMFMediaType** typeOut) {
    return CreateVideoType(width, height, MFVideoFormat_YUY2, width * height * 2, static_cast<INT32>(width * 2), typeOut);
}

void Nv12ToYuy2(const uint8_t* nv12, uint32_t w, uint32_t h, uint8_t* yuy2) {
    const uint8_t* yPlane = nv12;
    const uint8_t* uvPlane = nv12 + static_cast<size_t>(w) * h;
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* yRow = yPlane + static_cast<size_t>(y) * w;
        const uint8_t* uvRow = uvPlane + static_cast<size_t>(y / 2) * w;
        uint8_t* dst = yuy2 + static_cast<size_t>(y) * w * 2;
        for (uint32_t x = 0; x < w; x += 2) {
            dst[0] = yRow[x];
            dst[1] = uvRow[x];
            dst[2] = yRow[x + 1 < w ? x + 1 : x];
            dst[3] = uvRow[x + 1 < w ? x + 1 : x];
            dst += 4;
        }
    }
}

HRESULT ApplyStreamDeviceAttributes(IMFAttributes* attrs) {
    if (!attrs) {
        return E_POINTER;
    }
    attrs->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, kPinNameVideoCapture);
    attrs->SetUINT32(MF_DEVICESTREAM_STREAM_ID, 0);
    attrs->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1);
    attrs->SetUINT32(
        MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES,
        static_cast<UINT32>(MFFrameSourceTypes::MFFrameSourceTypes_Color));
    return S_OK;
}

HRESULT PublishLegacySensorProfile(IMFAttributes* sourceAttributes) {
    if (!sourceAttributes) {
        return E_POINTER;
    }
    IMFSensorProfileCollection* profiles = nullptr;
    HRESULT hr = MFCreateSensorProfileCollection(&profiles);
    if (FAILED(hr)) {
        // Profiles are recommended; skip if the SDK/runtime lacks them.
        return S_OK;
    }
    IMFSensorProfile* legacy = nullptr;
    hr = MFCreateSensorProfile(KSCAMERAPROFILE_Legacy, 0, nullptr, &legacy);
    if (SUCCEEDED(hr)) {
        legacy->AddProfileFilter(0, L"((RES==*;FRT<=30,1;SUT==*))");
        profiles->AddProfile(legacy);
        legacy->Release();
    }
    sourceAttributes->SetUnknown(MF_DEVICEMFT_SENSORPROFILE_COLLECTION, profiles);
    profiles->Release();
    return S_OK;
}

class SpareCamSource;

class SpareCamStream : public IMFMediaStream2 {
public:
    SpareCamStream() : ref_(1) { LockModule(); }
    ~SpareCamStream() { UnlockModule(); }

    HRESULT RuntimeClassInitialize(SpareCamSource* source, IMFStreamDescriptor* descriptor) {
        source_ = source;
        descriptor_ = descriptor;
        descriptor_->AddRef();
        HRESULT hr = MFCreateEventQueue(&events_);
        if (FAILED(hr)) {
            return hr;
        }
        hr = MFCreateAttributes(&attributes_, 8);
        if (FAILED(hr)) {
            return hr;
        }
        ApplyStreamDeviceAttributes(attributes_);
        ApplyStreamDeviceAttributes(descriptor_);
        return S_OK;
    }

    IMFAttributes* Attributes() const { return attributes_; }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown ||
            riid == IID_IMFMediaEventGenerator ||
            riid == IID_IMFMediaStream ||
            riid == IID_IMFMediaStream2) {
            *ppv = static_cast<IMFMediaStream2*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref_); }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = InterlockedDecrement(&ref_);
        if (n == 0) delete this;
        return n;
    }
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* cb, IUnknown* state) override {
        return events_ ? events_->BeginGetEvent(cb, state) : MF_E_SHUTDOWN;
    }
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override {
        return events_ ? events_->EndGetEvent(result, event) : MF_E_SHUTDOWN;
    }
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override {
        return events_ ? events_->GetEvent(flags, event) : MF_E_SHUTDOWN;
    }
    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID ext, HRESULT status, const PROPVARIANT* value) override {
        return events_ ? events_->QueueEventParamVar(type, ext, status, value) : MF_E_SHUTDOWN;
    }
    STDMETHODIMP GetMediaSource(IMFMediaSource** source) override;
    STDMETHODIMP GetStreamDescriptor(IMFStreamDescriptor** descriptor) override {
        if (!descriptor) return E_POINTER;
        if (!descriptor_) return MF_E_SHUTDOWN;
        descriptor_->AddRef();
        *descriptor = descriptor_;
        return S_OK;
    }
    STDMETHODIMP RequestSample(IUnknown* token) override;
    STDMETHODIMP SetStreamState(MF_STREAM_STATE value) override {
        switch (value) {
        case MF_STREAM_STATE_RUNNING:
            return Start();
        case MF_STREAM_STATE_STOPPED:
            return Stop();
        case MF_STREAM_STATE_PAUSED:
            streamState_ = value;
            return S_OK;
        default:
            return E_INVALIDARG;
        }
    }
    STDMETHODIMP GetStreamState(MF_STREAM_STATE* value) override {
        if (!value) return E_POINTER;
        *value = streamState_;
        return S_OK;
    }

    HRESULT Start() {
        streamState_ = MF_STREAM_STATE_RUNNING;
        PROPVARIANT empty{};
        PropVariantInit(&empty);
        return events_->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, &empty);
    }
    HRESULT Stop() {
        streamState_ = MF_STREAM_STATE_STOPPED;
        return events_->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr);
    }
    HRESULT Shutdown() {
        streamState_ = MF_STREAM_STATE_STOPPED;
        if (events_) {
            events_->Shutdown();
            events_->Release();
            events_ = nullptr;
        }
        if (descriptor_) {
            descriptor_->Release();
            descriptor_ = nullptr;
        }
        if (attributes_) {
            attributes_->Release();
            attributes_ = nullptr;
        }
        source_ = nullptr;
        return S_OK;
    }

private:
    HRESULT CreateSample(IMFSample** sampleOut, IUnknown* token);

    long ref_;
    SpareCamSource* source_ = nullptr;
    IMFStreamDescriptor* descriptor_ = nullptr;
    IMFAttributes* attributes_ = nullptr;
    IMFMediaEventQueue* events_ = nullptr;
    MF_STREAM_STATE streamState_ = MF_STREAM_STATE_STOPPED;
    LONGLONG sampleTime_ = 0;
    std::vector<uint8_t> scratch_;
    std::vector<uint8_t> lastNv12_;
    uint32_t lastW_ = 0;
    uint32_t lastH_ = 0;
};

class KsControl final : public IKsControl {
public:
    explicit KsControl(SpareCamSource* owner) : owner_(owner) {}
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;
    STDMETHODIMP KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG* bytes) override {
        if (bytes) *bytes = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }
    STDMETHODIMP KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG* bytes) override {
        if (bytes) *bytes = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }
    STDMETHODIMP KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG* bytes) override {
        if (bytes) *bytes = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }

private:
    SpareCamSource* owner_;
};

// Frame Server requires IMFMediaSourceEx + IMFGetService on the custom source.
// IMFSampleAllocatorControl is implemented by the Microsoft VirtualCamera sample.
class SpareCamSource : public IMFMediaSourceEx, public IMFGetService, public IMFSampleAllocatorControl {
public:
    SpareCamSource() : ref_(1), ks_(this) {
        LockModule();
        MFCreateAttributes(&attributes_, 8);
    }
    ~SpareCamSource() {
        Shutdown();
        UnlockModule();
    }

    HRESULT Initialize() {
        HRESULT hr = MFCreateEventQueue(&events_);
        if (FAILED(hr)) return hr;
        if (attributes_) {
            attributes_->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
            attributes_->SetString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, L"SpareCam");
            PublishLegacySensorProfile(attributes_);
        }
        // NV12 + YUY2 at 720p / 1080p / 360p @ exactly 30/1 — Teams negotiates among these.
        IMFMediaType* types[6] = {};
        hr = CreateNv12Type(1280, 720, &types[0]);
        if (SUCCEEDED(hr)) hr = CreateNv12Type(1920, 1080, &types[1]);
        if (SUCCEEDED(hr)) hr = CreateNv12Type(640, 360, &types[2]);
        if (SUCCEEDED(hr)) hr = CreateYuy2Type(1280, 720, &types[3]);
        if (SUCCEEDED(hr)) hr = CreateYuy2Type(1920, 1080, &types[4]);
        if (SUCCEEDED(hr)) hr = CreateYuy2Type(640, 360, &types[5]);
        if (SUCCEEDED(hr)) hr = MFCreateStreamDescriptor(0, 6, types, &streamDescriptor_);
        for (auto* type : types) {
            if (type) type->Release();
        }
        if (FAILED(hr)) return hr;
        ApplyStreamDeviceAttributes(streamDescriptor_);
        IMFMediaTypeHandler* handler = nullptr;
        hr = streamDescriptor_->GetMediaTypeHandler(&handler);
        if (SUCCEEDED(hr)) {
            IMFMediaType* current = nullptr;
            if (SUCCEEDED(CreateNv12Type(1280, 720, &current))) {
                handler->SetCurrentMediaType(current);
                current->Release();
            }
            handler->Release();
        }
        stream_ = new (std::nothrow) SpareCamStream();
        if (!stream_) return E_OUTOFMEMORY;
        hr = stream_->RuntimeClassInitialize(this, streamDescriptor_);
        if (FAILED(hr)) return hr;
        return S_OK;
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown ||
            riid == IID_IMFMediaEventGenerator ||
            riid == IID_IMFMediaSource ||
            riid == IID_IMFMediaSourceEx) {
            *ppv = static_cast<IMFMediaSourceEx*>(this);
            AddRef();
            return S_OK;
        }
        if (riid == IID_IMFGetService) {
            *ppv = static_cast<IMFGetService*>(this);
            AddRef();
            return S_OK;
        }
        if (riid == IID_IMFSampleAllocatorControl) {
            *ppv = static_cast<IMFSampleAllocatorControl*>(this);
            AddRef();
            return S_OK;
        }
        if (riid == __uuidof(IKsControl)) {
            *ppv = static_cast<IKsControl*>(&ks_);
            AddRef();
            return S_OK;
        }
        if (riid == IID_IMFAttributes && attributes_) {
            return attributes_->QueryInterface(riid, ppv);
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref_); }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = InterlockedDecrement(&ref_);
        if (n == 0) delete this;
        return n;
    }
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* cb, IUnknown* state) override {
        return events_ ? events_->BeginGetEvent(cb, state) : MF_E_SHUTDOWN;
    }
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override {
        return events_ ? events_->EndGetEvent(result, event) : MF_E_SHUTDOWN;
    }
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override {
        return events_ ? events_->GetEvent(flags, event) : MF_E_SHUTDOWN;
    }
    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID ext, HRESULT status, const PROPVARIANT* value) override {
        return events_ ? events_->QueueEventParamVar(type, ext, status, value) : MF_E_SHUTDOWN;
    }
    STDMETHODIMP GetCharacteristics(DWORD* characteristics) override {
        if (!characteristics) return E_POINTER;
        if (shutdown_) return MF_E_SHUTDOWN;
        *characteristics = MFMEDIASOURCE_IS_LIVE | MFMEDIASOURCE_DOES_NOT_USE_NETWORK;
        return S_OK;
    }
    STDMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** pd) override {
        if (!pd) return E_POINTER;
        if (shutdown_ || !streamDescriptor_) return MF_E_SHUTDOWN;
        HRESULT hr = MFCreatePresentationDescriptor(1, &streamDescriptor_, pd);
        if (SUCCEEDED(hr)) {
            (*pd)->SelectStream(0);
        }
        return hr;
    }
    STDMETHODIMP Start(IMFPresentationDescriptor* presentation, const GUID* timeFormat, const PROPVARIANT* start) override {
        if (shutdown_) return MF_E_SHUTDOWN;
        if (!presentation) return E_INVALIDARG;
        if (timeFormat && *timeFormat != GUID_NULL) return MF_E_UNSUPPORTED_TIME_FORMAT;

        BOOL selected = FALSE;
        IMFStreamDescriptor* selectedDescriptor = nullptr;
        HRESULT hr = presentation->GetStreamDescriptorByIndex(0, &selected, &selectedDescriptor);
        if (FAILED(hr)) return hr;
        if (selectedDescriptor) selectedDescriptor->Release();
        if (!selected) return MF_E_INVALIDREQUEST;

        // Create Global\ ring in Frame Server before samples are requested.
        wchar_t sid[256] = {};
        if (attributes_) {
            attributes_->GetString(SpareCamUserSidAttribute(), sid, 256, nullptr);
        }
        FrameBufferEnsureServer(sid[0] ? sid : nullptr);
        SourceLog("IMFMediaSource::Start bus=%ls server=%d", FrameBufferMappedPath(), FrameBufferIsServerOwner() ? 1 : 0);

        // Frame Server discovers IMFMediaStream2 through MENewStream / MEUpdatedStream.
        hr = events_->QueueEventParamUnk(
            announcedStream_ ? MEUpdatedStream : MENewStream,
            GUID_NULL,
            S_OK,
            static_cast<IMFMediaStream2*>(stream_));
        if (FAILED(hr)) return hr;
        announcedStream_ = true;

        started_ = true;
        if (stream_) {
            hr = stream_->Start();
            if (FAILED(hr)) return hr;
        }
        return events_->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, start);
    }
    STDMETHODIMP Stop() override {
        if (shutdown_) return MF_E_SHUTDOWN;
        started_ = false;
        if (stream_) stream_->Stop();
        return events_->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, nullptr);
    }
    STDMETHODIMP Pause() override {
        if (shutdown_) return MF_E_SHUTDOWN;
        return MF_E_INVALID_STATE_TRANSITION;
    }
    STDMETHODIMP Shutdown() override {
        if (shutdown_) return MF_E_SHUTDOWN;
        shutdown_ = true;
        if (stream_) {
            stream_->Shutdown();
            stream_->Release();
            stream_ = nullptr;
        }
        if (streamDescriptor_) {
            streamDescriptor_->Release();
            streamDescriptor_ = nullptr;
        }
        if (events_) {
            events_->Shutdown();
            events_->Release();
            events_ = nullptr;
        }
        if (attributes_) {
            attributes_->Release();
            attributes_ = nullptr;
        }
        return S_OK;
    }

    STDMETHODIMP GetSourceAttributes(IMFAttributes** sourceAttributes) override {
        if (!sourceAttributes) return E_POINTER;
        *sourceAttributes = nullptr;
        if (shutdown_ || !attributes_) return MF_E_SHUTDOWN;
        attributes_->AddRef();
        *sourceAttributes = attributes_;
        return S_OK;
    }
    STDMETHODIMP GetStreamAttributes(DWORD streamId, IMFAttributes** streamAttributes) override {
        if (!streamAttributes) return E_POINTER;
        *streamAttributes = nullptr;
        if (shutdown_ || !stream_) return MF_E_SHUTDOWN;
        if (streamId != 0 || !stream_->Attributes()) return MF_E_INVALIDSTREAMNUMBER;
        stream_->Attributes()->AddRef();
        *streamAttributes = stream_->Attributes();
        return S_OK;
    }
    STDMETHODIMP SetD3DManager(IUnknown*) override {
        // Software NV12 path; DXGI manager is optional.
        return S_OK;
    }

    STDMETHODIMP GetService(REFGUID, REFIID, LPVOID* object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        return MF_E_UNSUPPORTED_SERVICE;
    }

    STDMETHODIMP SetDefaultAllocator(DWORD, IUnknown*) override {
        // CPU path: MFCreate2DMediaBuffer (DoesNotNeedAllocator). Teams supplies no D3D manager.
        return S_OK;
    }
    STDMETHODIMP GetAllocatorUsage(DWORD streamId, DWORD* inputStreamId, MFSampleAllocatorUsage* usage) override {
        if (!inputStreamId || !usage) return E_POINTER;
        if (streamId != 0) return MF_E_INVALIDSTREAMNUMBER;
        *inputStreamId = streamId;
        *usage = MFSampleAllocatorUsage_DoesNotNeedAllocator;
        return S_OK;
    }

    SpareCamStream* stream() const { return stream_; }

private:
    long ref_;
    bool shutdown_ = false;
    bool started_ = false;
    bool announcedStream_ = false;
    IMFMediaEventQueue* events_ = nullptr;
    IMFStreamDescriptor* streamDescriptor_ = nullptr;
    SpareCamStream* stream_ = nullptr;
    IMFAttributes* attributes_ = nullptr;
    KsControl ks_;
    friend class KsControl;
};

STDMETHODIMP KsControl::QueryInterface(REFIID riid, void** ppv) { return owner_->QueryInterface(riid, ppv); }
STDMETHODIMP_(ULONG) KsControl::AddRef() { return owner_->AddRef(); }
STDMETHODIMP_(ULONG) KsControl::Release() { return owner_->Release(); }

STDMETHODIMP SpareCamStream::GetMediaSource(IMFMediaSource** source) {
    if (!source) return E_POINTER;
    if (!source_) return MF_E_SHUTDOWN;
    return source_->QueryInterface(IID_PPV_ARGS(source));
}

HRESULT SpareCamStream::CreateSample(IMFSample** sampleOut, IUnknown* token) {
    // Never block the pipeline waiting for the publisher — Teams lists the camera then
    // stays black if RequestSample stalls (research: answer every request immediately).
    IMFMediaTypeHandler* handler = nullptr;
    HRESULT hr = descriptor_->GetMediaTypeHandler(&handler);
    if (FAILED(hr)) return hr;
    IMFMediaType* type = nullptr;
    hr = handler->GetCurrentMediaType(&type);
    handler->Release();
    if (FAILED(hr)) return hr;

    UINT32 width = 1280;
    UINT32 height = 720;
    MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &width, &height);
    GUID subtype = MFVideoFormat_NV12;
    type->GetGUID(MF_MT_SUBTYPE, &subtype);
    type->Release();
    if (width == 0 || height == 0 || (width % 2) || (height % 2)) {
        width = 1280;
        height = 720;
    }
    const bool yuy2 = (subtype == MFVideoFormat_YUY2);
    const DWORD fourcc = yuy2 ? MAKEFOURCC('Y', 'U', 'Y', '2') : MAKEFOURCC('N', 'V', '1', '2');
    const DWORD size = yuy2 ? (width * height * 2) : (width * height * 3 / 2);

    if (scratch_.size() < kSlotPayloadBytes) {
        scratch_.resize(kSlotPayloadBytes);
    }
    uint32_t srcW = 0;
    uint32_t srcH = 0;
    uint64_t pts = 0;
    HRESULT read = FrameBufferRead(scratch_.data(), static_cast<uint32_t>(scratch_.size()), &srcW, &srcH, &pts);
    if (read == S_OK && srcW > 0 && srcH > 0) {
        lastNv12_.resize(static_cast<size_t>(srcW) * srcH * 3 / 2);
        memcpy(lastNv12_.data(), scratch_.data(), lastNv12_.size());
        lastW_ = srcW;
        lastH_ = srcH;
    } else if (!lastNv12_.empty()) {
        // Repeat last complete frame.
        memcpy(scratch_.data(), lastNv12_.data(), lastNv12_.size());
        srcW = lastW_;
        srcH = lastH_;
        read = S_OK;
    }

    static LONG s_sampleLog = 0;
    const LONG n = InterlockedIncrement(&s_sampleLog);
    if (n <= 5 || (n % 90) == 0) {
        SourceLog(
            "CreateSample negotiated=%ux%u yuy2=%d read=0x%08lX src=%ux%u path=%ls",
            width,
            height,
            yuy2 ? 1 : 0,
            static_cast<unsigned long>(read),
            srcW,
            srcH,
            FrameBufferMappedPath());
    }

    IMFMediaBuffer* buffer = nullptr;
    hr = MFCreate2DMediaBuffer(width, height, fourcc, FALSE, &buffer);
    if (FAILED(hr)) {
        // Older SDKs / fallback.
        hr = MFCreateMemoryBuffer(size, &buffer);
    }
    if (FAILED(hr)) return hr;

    BYTE* data = nullptr;
    LONG pitch = 0;
    DWORD maxLen = 0;
    DWORD curLen = 0;
    IMF2DBuffer* buffer2d = nullptr;
    if (SUCCEEDED(buffer->QueryInterface(IID_PPV_ARGS(&buffer2d)))) {
        hr = buffer2d->Lock2D(&data, &pitch);
        if (SUCCEEDED(hr)) {
            if (yuy2) {
                std::vector<uint8_t> nv12(static_cast<size_t>(width) * height * 3 / 2);
                if (read == S_OK && srcW > 0 && srcH > 0) {
                    ScaleOrCopyNv12(scratch_.data(), srcW, srcH, nv12.data(), width, height);
                } else {
                    FillBlackNv12(nv12.data(), width, height);
                }
                // Contiguous YUY2 into 2D buffer row by row if pitch != width*2.
                std::vector<uint8_t> yuy2Frame(static_cast<size_t>(width) * height * 2);
                Nv12ToYuy2(nv12.data(), width, height, yuy2Frame.data());
                for (UINT32 row = 0; row < height; ++row) {
                    memcpy(data + static_cast<size_t>(row) * pitch, yuy2Frame.data() + static_cast<size_t>(row) * width * 2, width * 2);
                }
            } else {
                std::vector<uint8_t> nv12(static_cast<size_t>(width) * height * 3 / 2);
                if (read == S_OK && srcW > 0 && srcH > 0) {
                    ScaleOrCopyNv12(scratch_.data(), srcW, srcH, nv12.data(), width, height);
                } else {
                    FillBlackNv12(nv12.data(), width, height);
                }
                // NV12: Y plane then UV. Pitch applies to Y rows.
                for (UINT32 row = 0; row < height; ++row) {
                    memcpy(data + static_cast<size_t>(row) * pitch, nv12.data() + static_cast<size_t>(row) * width, width);
                }
                uint8_t* uvDst = data + static_cast<size_t>(pitch) * height;
                const uint8_t* uvSrc = nv12.data() + static_cast<size_t>(width) * height;
                for (UINT32 row = 0; row < height / 2; ++row) {
                    memcpy(uvDst + static_cast<size_t>(row) * pitch, uvSrc + static_cast<size_t>(row) * width, width);
                }
            }
            buffer2d->Unlock2D();
        }
        buffer2d->Release();
    } else {
        hr = buffer->Lock(&data, &maxLen, &curLen);
        if (SUCCEEDED(hr)) {
            if (yuy2) {
                std::vector<uint8_t> nv12(static_cast<size_t>(width) * height * 3 / 2);
                if (read == S_OK && srcW > 0 && srcH > 0) {
                    ScaleOrCopyNv12(scratch_.data(), srcW, srcH, nv12.data(), width, height);
                } else {
                    FillBlackNv12(nv12.data(), width, height);
                }
                Nv12ToYuy2(nv12.data(), width, height, data);
            } else if (read == S_OK && srcW > 0 && srcH > 0) {
                ScaleOrCopyNv12(scratch_.data(), srcW, srcH, data, width, height);
            } else {
                FillBlackNv12(data, width, height);
            }
            buffer->Unlock();
            buffer->SetCurrentLength(size);
        }
    }

    IMFSample* sample = nullptr;
    if (SUCCEEDED(hr)) hr = MFCreateSample(&sample);
    if (SUCCEEDED(hr)) hr = sample->AddBuffer(buffer);
    buffer->Release();
    if (FAILED(hr)) {
        if (sample) sample->Release();
        return hr;
    }

    const LONGLONG duration = 333333; // 30 fps
    const LONGLONG now = MFGetSystemTime();
    sample->SetSampleTime(now);
    sample->SetSampleDuration(duration);
    sampleTime_ = now + duration;
    sample->SetUINT32(MFSampleExtension_CleanPoint, TRUE);
    if (token) {
        sample->SetUnknown(MFSampleExtension_Token, token);
    }
    *sampleOut = sample;
    return S_OK;
}

STDMETHODIMP SpareCamStream::RequestSample(IUnknown* token) {
    if (!events_ || !descriptor_) return MF_E_SHUTDOWN;
    if (streamState_ != MF_STREAM_STATE_RUNNING) return MF_E_MEDIA_SOURCE_WRONGSTATE;
    IMFSample* sample = nullptr;
    HRESULT hr = CreateSample(&sample, token);
    if (FAILED(hr)) return hr;
    hr = events_->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample);
    sample->Release();
    return hr;
}

// Frame Server CoCreates the virtual-camera CLSID as IMFActivate, then ActivateObject.
// Returning only IMFMediaSource from the class factory makes Start fail with E_NOINTERFACE.
class SpareCamActivate : public IMFActivate {
public:
    SpareCamActivate() : ref_(1) {
        LockModule();
        MFCreateAttributes(&store_, 8);
    }
    ~SpareCamActivate() {
        DetachObject();
        if (store_) {
            store_->Release();
            store_ = nullptr;
        }
        UnlockModule();
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IMFAttributes || riid == IID_IMFActivate) {
            *ppv = static_cast<IMFActivate*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref_); }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = InterlockedDecrement(&ref_);
        if (n == 0) delete this;
        return n;
    }

    STDMETHODIMP ActivateObject(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        SourceLog("IMFActivate::ActivateObject");

        if (!source_) {
            IMFMediaSource* source = nullptr;
            HRESULT hr = CreateSpareCamSource(&source);
            if (FAILED(hr)) {
                SourceLog("CreateSpareCamSource failed hr=0x%08lX", static_cast<unsigned long>(hr));
                return hr;
            }

            // Pipeline attributes set on the activate must land on the source store.
            IMFMediaSourceEx* sourceEx = nullptr;
            if (SUCCEEDED(source->QueryInterface(IID_PPV_ARGS(&sourceEx)))) {
                IMFAttributes* sourceAttrs = nullptr;
                if (SUCCEEDED(sourceEx->GetSourceAttributes(&sourceAttrs))) {
                    if (store_) {
                        store_->CopyAllItems(sourceAttrs);
                    }
                    sourceAttrs->Release();
                }
                sourceEx->Release();
            }
            source_ = source;
        }

        return source_->QueryInterface(riid, ppv);
    }
    STDMETHODIMP ShutdownObject() override {
        if (source_) {
            source_->Shutdown();
        }
        return S_OK;
    }
    STDMETHODIMP DetachObject() override {
        if (source_) {
            source_->Release();
            source_ = nullptr;
        }
        return S_OK;
    }

    STDMETHODIMP GetItem(REFGUID k, PROPVARIANT* v) override { return store_ ? store_->GetItem(k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP GetItemType(REFGUID k, MF_ATTRIBUTE_TYPE* t) override { return store_ ? store_->GetItemType(k, t) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP CompareItem(REFGUID k, REFPROPVARIANT v, BOOL* r) override { return store_ ? store_->CompareItem(k, v, r) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP Compare(IMFAttributes* a, MF_ATTRIBUTES_MATCH_TYPE m, BOOL* r) override { return store_ ? store_->Compare(a, m, r) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP GetUINT32(REFGUID k, UINT32* v) override { return store_ ? store_->GetUINT32(k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP GetUINT64(REFGUID k, UINT64* v) override { return store_ ? store_->GetUINT64(k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP GetDouble(REFGUID k, double* v) override { return store_ ? store_->GetDouble(k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP GetGUID(REFGUID k, GUID* v) override { return store_ ? store_->GetGUID(k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP GetStringLength(REFGUID k, UINT32* v) override { return store_ ? store_->GetStringLength(k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP GetString(REFGUID k, LPWSTR v, UINT32 s, UINT32* l) override { return store_ ? store_->GetString(k, v, s, l) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP GetAllocatedString(REFGUID k, LPWSTR* v, UINT32* l) override { return store_ ? store_->GetAllocatedString(k, v, l) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP GetBlobSize(REFGUID k, UINT32* v) override { return store_ ? store_->GetBlobSize(k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP GetBlob(REFGUID k, UINT8* v, UINT32 s, UINT32* l) override { return store_ ? store_->GetBlob(k, v, s, l) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP GetAllocatedBlob(REFGUID k, UINT8** v, UINT32* l) override { return store_ ? store_->GetAllocatedBlob(k, v, l) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP GetUnknown(REFGUID k, REFIID i, LPVOID* v) override { return store_ ? store_->GetUnknown(k, i, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP SetItem(REFGUID k, REFPROPVARIANT v) override { return store_ ? store_->SetItem(k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP DeleteItem(REFGUID k) override { return store_ ? store_->DeleteItem(k) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP DeleteAllItems() override { return store_ ? store_->DeleteAllItems() : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP SetUINT32(REFGUID k, UINT32 v) override { return store_ ? store_->SetUINT32(k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP SetUINT64(REFGUID k, UINT64 v) override { return store_ ? store_->SetUINT64(k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP SetDouble(REFGUID k, double v) override { return store_ ? store_->SetDouble(k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP SetGUID(REFGUID k, REFGUID v) override { return store_ ? store_->SetGUID(k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP SetString(REFGUID k, LPCWSTR v) override { return store_ ? store_->SetString(k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP SetBlob(REFGUID k, const UINT8* v, UINT32 s) override { return store_ ? store_->SetBlob(k, v, s) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP SetUnknown(REFGUID k, IUnknown* v) override { return store_ ? store_->SetUnknown(k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP LockStore() override { return store_ ? store_->LockStore() : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP UnlockStore() override { return store_ ? store_->UnlockStore() : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP GetCount(UINT32* c) override { return store_ ? store_->GetCount(c) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP GetItemByIndex(UINT32 i, GUID* k, PROPVARIANT* v) override { return store_ ? store_->GetItemByIndex(i, k, v) : MF_E_NOT_INITIALIZED; }
    STDMETHODIMP CopyAllItems(IMFAttributes* d) override { return store_ ? store_->CopyAllItems(d) : MF_E_NOT_INITIALIZED; }

private:
    long ref_;
    IMFAttributes* store_ = nullptr;
    IMFMediaSource* source_ = nullptr;
};

class ClassFactory : public IClassFactory {
public:
    ClassFactory() : ref_(1) { LockModule(); }
    ~ClassFactory() { UnlockModule(); }
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref_); }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = InterlockedDecrement(&ref_);
        if (n == 0) delete this;
        return n;
    }
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        if (outer) return CLASS_E_NOAGGREGATION;
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        auto* activate = new (std::nothrow) SpareCamActivate();
        if (!activate) return E_OUTOFMEMORY;
        const HRESULT hr = activate->QueryInterface(riid, ppv);
        activate->Release();
        return hr;
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        if (lock) LockModule();
        else UnlockModule();
        return S_OK;
    }

private:
    long ref_;
};
}

void LockModule() { InterlockedIncrement(&g_locks); }
void UnlockModule() { InterlockedDecrement(&g_locks); }
long ModuleLocks() { return g_locks; }

HRESULT CreateSpareCamSource(IMFMediaSource** source) {
    if (!source) return E_POINTER;
    MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET);
    auto* object = new (std::nothrow) SpareCamSource();
    if (!object) return E_OUTOFMEMORY;
    HRESULT hr = object->Initialize();
    if (FAILED(hr)) {
        object->Release();
        return hr;
    }
    *source = object;
    return S_OK;
}

const GUID& SpareCamSourceClsid() { return kSourceClsid; }

HRESULT SpareCamCreateClassFactory(REFIID riid, void** ppv) {
    auto* factory = new (std::nothrow) ClassFactory();
    if (!factory) return E_OUTOFMEMORY;
    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}
