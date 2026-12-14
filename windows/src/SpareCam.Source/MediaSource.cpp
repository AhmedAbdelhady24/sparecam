#include "MediaSource.h"

#include "FrameBuffer.h"

#include <ks.h>
#include <ksproxy.h>
#include <mfapi.h>
#include <mferror.h>
#include <new>
#include <vector>

namespace {
const GUID kSourceClsid = {0x6F1C8A24, 0x9B37, 0x4E5D, {0xA1, 0xC0, 0x7D, 0x2E, 0x4B, 0x8F, 0x91, 0xA6}};

long g_locks = 0;

void ScaleOrCopyNv12(const uint8_t* src, uint32_t sw, uint32_t sh, uint8_t* dst, uint32_t dw, uint32_t dh) {
    if (sw == dw && sh == dh) {
        memcpy(dst, src, static_cast<size_t>(dw) * dh * 3 / 2);
        return;
    }
    if (sw == 0 || sh == 0 || dw == 0 || dh == 0) {
        return;
    }
    for (uint32_t y = 0; y < dh; ++y) {
        const uint32_t sy = y * sh / dh;
        for (uint32_t x = 0; x < dw; ++x) {
            const uint32_t sx = x * sw / dw;
            dst[y * dw + x] = src[sy * sw + sx];
        }
    }
    const uint8_t* srcUv = src + static_cast<size_t>(sw) * sh;
    uint8_t* dstUv = dst + static_cast<size_t>(dw) * dh;
    const uint32_t scw = sw / 2;
    const uint32_t sch = sh / 2;
    const uint32_t dcw = dw / 2;
    const uint32_t dch = dh / 2;
    if (scw == 0 || sch == 0 || dcw == 0 || dch == 0) {
        return;
    }
    for (uint32_t y = 0; y < dch; ++y) {
        const uint32_t sy = y * sch / dch;
        for (uint32_t x = 0; x < dcw; ++x) {
            const uint32_t sx = x * scw / dcw;
            const size_t s = (static_cast<size_t>(sy) * scw + sx) * 2;
            const size_t d = (static_cast<size_t>(y) * dcw + x) * 2;
            dstUv[d] = srcUv[s];
            dstUv[d + 1] = srcUv[s + 1];
        }
    }
}

void FillBlackNv12(uint8_t* dst, uint32_t w, uint32_t h) {
    const size_t yBytes = static_cast<size_t>(w) * h;
    memset(dst, 0, yBytes);
    memset(dst + yBytes, 128, yBytes / 2);
}

HRESULT CreateNv12Type(UINT32 width, UINT32 height, IMFMediaType** typeOut) {
    IMFMediaType* type = nullptr;
    HRESULT hr = MFCreateMediaType(&type);
    if (FAILED(hr)) {
        return hr;
    }
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    MFSetAttributeSize(type, MF_MT_FRAME_SIZE, width, height);
    MFSetAttributeRatio(type, MF_MT_FRAME_RATE, 30, 1);
    MFSetAttributeRatio(type, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    type->SetUINT32(MF_MT_DEFAULT_STRIDE, width);
    type->SetUINT32(MF_MT_SAMPLE_SIZE, width * height * 3 / 2);
    type->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE);
    type->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
    *typeOut = type;
    return S_OK;
}

class SpareCamSource;

class SpareCamStream : public IMFMediaStream {
public:
    SpareCamStream() : ref_(1) { LockModule(); }
    ~SpareCamStream() { UnlockModule(); }

    HRESULT RuntimeClassInitialize(SpareCamSource* source, IMFStreamDescriptor* descriptor) {
        source_ = source;
        descriptor_ = descriptor;
        descriptor_->AddRef();
        return MFCreateEventQueue(&events_);
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IMFMediaEventGenerator || riid == IID_IMFMediaStream) {
            *ppv = static_cast<IMFMediaStream*>(this);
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
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* cb, IUnknown* state) override { return events_ ? events_->BeginGetEvent(cb, state) : MF_E_SHUTDOWN; }
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override { return events_ ? events_->EndGetEvent(result, event) : MF_E_SHUTDOWN; }
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override { return events_ ? events_->GetEvent(flags, event) : MF_E_SHUTDOWN; }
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

    HRESULT Start() {
        started_ = true;
        PROPVARIANT empty{};
        PropVariantInit(&empty);
        return events_->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, &empty);
    }
    HRESULT Stop() {
        started_ = false;
        return events_->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr);
    }
    HRESULT Shutdown() {
        started_ = false;
        if (events_) {
            events_->Shutdown();
            events_->Release();
            events_ = nullptr;
        }
        if (descriptor_) {
            descriptor_->Release();
            descriptor_ = nullptr;
        }
        source_ = nullptr;
        return S_OK;
    }

private:
    HRESULT CreateSample(IMFSample** sampleOut, IUnknown* token);

    long ref_;
    SpareCamSource* source_ = nullptr;
    IMFStreamDescriptor* descriptor_ = nullptr;
    IMFMediaEventQueue* events_ = nullptr;
    bool started_ = false;
    LONGLONG sampleTime_ = 0;
    std::vector<uint8_t> scratch_;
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

class SpareCamSource : public IMFMediaSource {
public:
    SpareCamSource() : ref_(1), ks_(this) {
        LockModule();
        MFCreateAttributes(&attributes_, 4);
    }
    ~SpareCamSource() {
        Shutdown();
        UnlockModule();
    }

    HRESULT Initialize() {
        HRESULT hr = MFCreateEventQueue(&events_);
        if (FAILED(hr)) return hr;
        IMFMediaType* types[3] = {};
        hr = CreateNv12Type(640, 480, &types[0]);
        if (SUCCEEDED(hr)) hr = CreateNv12Type(1280, 720, &types[1]);
        if (SUCCEEDED(hr)) hr = CreateNv12Type(1920, 1080, &types[2]);
        if (SUCCEEDED(hr)) hr = MFCreateStreamDescriptor(0, 3, types, &streamDescriptor_);
        for (auto* type : types) {
            if (type) type->Release();
        }
        if (FAILED(hr)) return hr;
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
        if (riid == IID_IUnknown || riid == IID_IMFMediaEventGenerator || riid == IID_IMFMediaSource) {
            *ppv = static_cast<IMFMediaSource*>(this);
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
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* cb, IUnknown* state) override { return events_ ? events_->BeginGetEvent(cb, state) : MF_E_SHUTDOWN; }
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override { return events_ ? events_->EndGetEvent(result, event) : MF_E_SHUTDOWN; }
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override { return events_ ? events_->GetEvent(flags, event) : MF_E_SHUTDOWN; }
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
    STDMETHODIMP Start(IMFPresentationDescriptor*, const GUID*, const PROPVARIANT* start) override {
        if (shutdown_) return MF_E_SHUTDOWN;
        started_ = true;
        if (stream_) stream_->Start();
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
        return events_->QueueEventParamVar(MESourcePaused, GUID_NULL, S_OK, nullptr);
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

    SpareCamStream* stream() const { return stream_; }

private:
    long ref_;
    bool shutdown_ = false;
    bool started_ = false;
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
    *source = source_;
    source_->AddRef();
    return S_OK;
}

HRESULT SpareCamStream::CreateSample(IMFSample** sampleOut, IUnknown* token) {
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
    type->Release();
    if (width == 0 || height == 0 || (width % 2) || (height % 2)) {
        width = 1280;
        height = 720;
    }
    const DWORD size = width * height * 3 / 2;
    if (scratch_.size() < kFrameBytes) {
        scratch_.resize(kFrameBytes);
    }
    uint32_t srcW = 0;
    uint32_t srcH = 0;
    uint64_t pts = 0;
    const HRESULT read = FrameBufferRead(scratch_.data(), static_cast<uint32_t>(scratch_.size()), &srcW, &srcH, &pts);
    IMFMediaBuffer* buffer = nullptr;
    hr = MFCreateMemoryBuffer(size, &buffer);
    if (FAILED(hr)) return hr;
    BYTE* data = nullptr;
    DWORD maxLen = 0;
    hr = buffer->Lock(&data, &maxLen, nullptr);
    if (SUCCEEDED(hr)) {
        if (read == S_OK && srcW > 0 && srcH > 0) {
            ScaleOrCopyNv12(scratch_.data(), srcW, srcH, data, width, height);
        } else {
            FillBlackNv12(data, width, height);
        }
        buffer->Unlock();
        buffer->SetCurrentLength(size);
    }
    IMFSample* sample = nullptr;
    if (SUCCEEDED(hr)) hr = MFCreateSample(&sample);
    if (SUCCEEDED(hr)) hr = sample->AddBuffer(buffer);
    buffer->Release();
    if (FAILED(hr)) {
        if (sample) sample->Release();
        return hr;
    }
    const LONGLONG duration = 333333;
    sample->SetSampleTime(sampleTime_);
    sample->SetSampleDuration(duration);
    sampleTime_ += duration;
    if (token) {
        sample->SetUnknown(MFSampleExtension_Token, token);
    }
    *sampleOut = sample;
    return S_OK;
}

STDMETHODIMP SpareCamStream::RequestSample(IUnknown* token) {
    if (!events_ || !descriptor_) return MF_E_SHUTDOWN;
    if (!started_) return MF_E_MEDIA_SOURCE_WRONGSTATE;
    IMFSample* sample = nullptr;
    HRESULT hr = CreateSample(&sample, token);
    if (FAILED(hr)) return hr;
    hr = events_->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample);
    sample->Release();
    return hr;
}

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
        IMFMediaSource* source = nullptr;
        HRESULT hr = CreateSpareCamSource(&source);
        if (FAILED(hr)) return hr;
        hr = source->QueryInterface(riid, ppv);
        source->Release();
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
