#include "FrameBuffer.h"
#include "SourceLog.h"

#include <sddl.h>
#include <cstring>
#include <string>

namespace {
// {A7C3E9F1-2B4D-4E6A-9C8F-1D2E3F4A5B6D}
const GUID kUserSidAttr = {0xA7C3E9F1, 0x2B4D, 0x4E6A, {0x9C, 0x8F, 0x1D, 0x2E, 0x3F, 0x4A, 0x5B, 0x6D}};

#pragma pack(push, 1)
struct RingControl {
    uint32_t magic;
    uint32_t version;
    uint32_t slotCount;
    uint32_t slotBytes;
    uint64_t generation;
    uint64_t heartbeatQpc;
    uint32_t writeIndex;
    uint32_t pad;
    uint32_t producerPid;
    uint32_t flags;
};
struct SlotHeader {
    uint64_t seq; // seqlock: odd = writing, even = complete
    FrameHeader frame;
};
#pragma pack(pop)

HANDLE g_mapping = nullptr;
HANDLE g_ready = nullptr;
void* g_view = nullptr;
bool g_usedLocalFallback = false;
bool g_isServerOwner = false;
std::wstring g_mappedPath;
std::wstring g_userSid;
wchar_t g_pathBuf[256] = {};

bool IsSessionZero() {
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    return session == 0;
}

std::wstring FramesName() {
    if (g_userSid.empty()) {
        return L"Global\\SpareCam_Frames";
    }
    return L"Global\\SpareCam_Frames_" + g_userSid;
}

std::wstring ReadyName() {
    if (g_userSid.empty()) {
        return L"Global\\SpareCam_Ready";
    }
    return L"Global\\SpareCam_Ready_" + g_userSid;
}

bool BuildSaForSid(const wchar_t* userSid, SECURITY_ATTRIBUTES* sa, PSECURITY_DESCRIPTOR* sdOut) {
    *sdOut = nullptr;
    // Local Service + SYSTEM + Administrators + owning user. No NULL DACL.
    std::wstring sddl = L"D:P(A;;GA;;;LS)(A;;GA;;;SY)(A;;GA;;;BA)";
    if (userSid && userSid[0]) {
        sddl += L"(A;;GA;;;";
        sddl += userSid;
        sddl += L")";
    } else {
        sddl += L"(A;;GA;;;IU)"; // interactive users as fallback
    }
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) {
        SourceLog("BuildSaForSid ConvertSDDL failed err=%lu", GetLastError());
        return false;
    }
    sa->nLength = sizeof(*sa);
    sa->lpSecurityDescriptor = sd;
    sa->bInheritHandle = FALSE;
    *sdOut = sd;
    return true;
}

RingControl* Control() {
    return static_cast<RingControl*>(g_view);
}

uint8_t* SlotBase(uint32_t index) {
    auto* base = static_cast<uint8_t*>(g_view);
    return base + 256 + index * kSlotBytes;
}

SlotHeader* SlotAt(uint32_t index) {
    return reinterpret_cast<SlotHeader*>(SlotBase(index));
}

HRESULT MapViewFromHandle(HANDLE mapping) {
    void* view = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, kRingBytes);
    if (!view) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    g_mapping = mapping;
    g_view = view;
    wcsncpy_s(g_pathBuf, FramesName().c_str(), _TRUNCATE);
    g_mappedPath = g_pathBuf;
    return S_OK;
}

HRESULT CreateServerObjects() {
    if (g_view) {
        return S_OK;
    }
    SECURITY_ATTRIBUTES sa{};
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!BuildSaForSid(g_userSid.c_str(), &sa, &sd)) {
        return E_FAIL;
    }

    const std::wstring frames = FramesName();
    const std::wstring ready = ReadyName();
    HANDLE mapping = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        &sa,
        PAGE_READWRITE,
        0,
        kRingBytes,
        frames.c_str());
    const DWORD mapErr = GetLastError();
    if (!mapping) {
        LocalFree(sd);
        SourceLog("CreateFileMapping %ls failed err=%lu", frames.c_str(), mapErr);
        return HRESULT_FROM_WIN32(mapErr);
    }

    HANDLE event = CreateEventW(&sa, FALSE, FALSE, ready.c_str());
    if (!event) {
        const DWORD err = GetLastError();
        CloseHandle(mapping);
        LocalFree(sd);
        SourceLog("CreateEvent %ls failed err=%lu", ready.c_str(), err);
        return HRESULT_FROM_WIN32(err);
    }
    LocalFree(sd);

    HRESULT hr = MapViewFromHandle(mapping);
    if (FAILED(hr)) {
        CloseHandle(event);
        CloseHandle(mapping);
        return hr;
    }
    g_ready = event;
    g_isServerOwner = true;
    g_usedLocalFallback = false;

    auto* ctrl = Control();
    if (ctrl->magic != kFrameMagic || ctrl->version != kRingVersion) {
        ZeroMemory(g_view, kRingBytes);
        ctrl->magic = kFrameMagic;
        ctrl->version = kRingVersion;
        ctrl->slotCount = kRingSlots;
        ctrl->slotBytes = kSlotBytes;
    }
    SourceLogW(L"FrameBufferEnsureServer OK mapping=%s", frames.c_str());
    return S_OK;
}

HRESULT OpenPublisherObjects() {
    if (g_view) {
        return S_OK;
    }
    const std::wstring frames = FramesName();
    const std::wstring ready = ReadyName();
    HANDLE mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, frames.c_str());
    if (!mapping) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    HANDLE event = OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, ready.c_str());
    // Event is optional for writing; mapping is required.
    HRESULT hr = MapViewFromHandle(mapping);
    if (FAILED(hr)) {
        if (event) CloseHandle(event);
        CloseHandle(mapping);
        return hr;
    }
    g_ready = event;
    g_isServerOwner = false;
    g_usedLocalFallback = false;
    SourceLogW(L"FrameBufferEnsurePublisher OK mapping=%s", frames.c_str());
    return S_OK;
}
}

const GUID& SpareCamUserSidAttribute() {
    return kUserSidAttr;
}

void FrameBufferClose() {
    if (g_view) {
        UnmapViewOfFile(g_view);
        g_view = nullptr;
    }
    if (g_mapping) {
        CloseHandle(g_mapping);
        g_mapping = nullptr;
    }
    if (g_ready) {
        CloseHandle(g_ready);
        g_ready = nullptr;
    }
    g_mappedPath.clear();
    g_pathBuf[0] = L'\0';
    g_isServerOwner = false;
}

void FrameBufferSetUserSid(const wchar_t* sid) {
    std::wstring next = sid ? sid : L"";
    // SID strings use hyphens; strip characters illegal in object names.
    for (auto& ch : next) {
        if (ch == L'\\') {
            ch = L'_';
        }
    }
    if (next == g_userSid) {
        return;
    }
    // Mapping name includes the SID — reopen after a change.
    FrameBufferClose();
    g_userSid = std::move(next);
}

HRESULT FrameBufferEnsureServer(const wchar_t* userSid) {
    if (userSid && userSid[0]) {
        FrameBufferSetUserSid(userSid);
    } else if (g_userSid.empty()) {
        // Fallback: SID file written by the user-session publisher before Start.
        HANDLE file = CreateFileW(
            L"C:\\ProgramData\\SpareCam\\owner.sid",
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            wchar_t sid[256] = {};
            DWORD read = 0;
            if (ReadFile(file, sid, sizeof(sid) - sizeof(wchar_t), &read, nullptr) && read >= sizeof(wchar_t)) {
                sid[read / sizeof(wchar_t)] = L'\0';
                if (sid[0]) {
                    FrameBufferSetUserSid(sid);
                }
            }
            CloseHandle(file);
        }
    }
    return CreateServerObjects();
}

HRESULT FrameBufferEnsurePublisher() {
    return OpenPublisherObjects();
}

HRESULT FrameBufferEnsure() {
    if (g_view) {
        return S_OK;
    }
    if (IsSessionZero()) {
        return CreateServerObjects();
    }
    // Publisher: prefer opening objects Frame Server created. Admin/CI can create Global\.
    HRESULT hr = OpenPublisherObjects();
    if (SUCCEEDED(hr)) {
        return hr;
    }
    hr = CreateServerObjects();
    if (SUCCEEDED(hr)) {
        SourceLog("FrameBufferEnsure publisher created Global\\ mapping (admin/CI path)");
        return hr;
    }
    SourceLog("FrameBufferEnsure publisher open+create failed hr=0x%08lX", static_cast<unsigned long>(hr));
    return hr;
}

bool FrameBufferUsedLocalFallback() {
    return g_usedLocalFallback;
}

bool FrameBufferIsServerOwner() {
    return g_isServerOwner;
}

const wchar_t* FrameBufferMappedPath() {
    return g_mappedPath.empty() ? L"" : g_mappedPath.c_str();
}

HRESULT FrameBufferWrite(int width, int height, const uint8_t* nv12, int size, int64_t ptsUs) {
    if (width <= 0 || height <= 0 || nv12 == nullptr || size <= 0) {
        return E_INVALIDARG;
    }
    if (static_cast<DWORD>(size) > kSlotPayloadBytes) {
        return E_INVALIDARG;
    }

    HRESULT hr = S_OK;
    if (!g_view) {
        // Retry open — mapping appears when Frame Server starts the stream for Teams/Camera.
        for (int attempt = 0; attempt < 25; ++attempt) {
            hr = FrameBufferEnsure();
            if (SUCCEEDED(hr) && g_view) {
                break;
            }
            Sleep(40);
        }
        if (!g_view) {
            return HRESULT_FROM_WIN32(ERROR_NOT_READY);
        }
    }

    auto* ctrl = Control();
    const uint32_t index = ctrl->writeIndex % kRingSlots;
    auto* slot = SlotAt(index);
    uint8_t* payload = reinterpret_cast<uint8_t*>(slot) + sizeof(SlotHeader);

    // Seqlock: odd while writing.
    InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&slot->seq), static_cast<LONG64>(slot->seq | 1ULL));
    MemoryBarrier();

    slot->frame.magic = kFrameMagic;
    slot->frame.width = static_cast<uint32_t>(width);
    slot->frame.height = static_cast<uint32_t>(height);
    slot->frame.stride = static_cast<uint32_t>(width);
    slot->frame.ptsUs = static_cast<uint64_t>(ptsUs);
    slot->frame.payloadBytes = static_cast<uint32_t>(size);
    slot->frame.flags = kFrameFlagActive;
    slot->frame.frameIndex = ctrl->generation + 1;
    memcpy(payload, nv12, static_cast<size_t>(size));

    MemoryBarrier();
    InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&slot->seq), static_cast<LONG64>((slot->seq | 1ULL) + 1ULL));

    ctrl->generation = slot->frame.frameIndex;
    ctrl->writeIndex = index + 1;
    ctrl->producerPid = GetCurrentProcessId();
    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    ctrl->heartbeatQpc = static_cast<uint64_t>(qpc.QuadPart);
    ctrl->magic = kFrameMagic;
    ctrl->version = kRingVersion;
    ctrl->slotCount = kRingSlots;
    ctrl->slotBytes = kSlotBytes;
    ctrl->flags = kFrameFlagActive;

    if (g_ready) {
        SetEvent(g_ready);
    }
    if ((slot->frame.frameIndex % 30) == 1) {
        SourceLog(
            "FrameBufferWrite ring idx=%llu %ux%u bytes=%u server=%d",
            static_cast<unsigned long long>(slot->frame.frameIndex),
            slot->frame.width,
            slot->frame.height,
            slot->frame.payloadBytes,
            g_isServerOwner ? 1 : 0);
    }
    return S_OK;
}

HRESULT FrameBufferRead(uint8_t* dest, uint32_t destBytes, uint32_t* width, uint32_t* height, uint64_t* ptsUs) {
    if (!dest || !width || !height || !ptsUs) {
        return E_POINTER;
    }
    if (!g_view) {
        HRESULT hr = FrameBufferEnsure();
        if (FAILED(hr) || !g_view) {
            return S_FALSE;
        }
    }

    auto* ctrl = Control();
    if (ctrl->magic != kFrameMagic || ctrl->slotCount == 0) {
        return S_FALSE;
    }

    // Newest slot first; seqlock retry up to 3 times per slot.
    for (uint32_t n = 0; n < kRingSlots; ++n) {
        const uint32_t index = (ctrl->writeIndex + kRingSlots - 1 - n) % kRingSlots;
        auto* slot = SlotAt(index);
        for (int attempt = 0; attempt < 3; ++attempt) {
            const uint64_t seq1 = slot->seq;
            MemoryBarrier();
            if ((seq1 & 1ULL) != 0) {
                continue; // writer in progress
            }
            FrameHeader hdr = slot->frame;
            if (hdr.magic != kFrameMagic || (hdr.flags & kFrameFlagActive) == 0 || hdr.payloadBytes == 0) {
                break;
            }
            if (hdr.payloadBytes > destBytes || hdr.payloadBytes > kSlotPayloadBytes) {
                break;
            }
            const uint8_t* payload = reinterpret_cast<const uint8_t*>(slot) + sizeof(SlotHeader);
            memcpy(dest, payload, hdr.payloadBytes);
            MemoryBarrier();
            const uint64_t seq2 = slot->seq;
            if (seq1 == seq2 && (seq2 & 1ULL) == 0) {
                *width = hdr.width;
                *height = hdr.height;
                *ptsUs = hdr.ptsUs;
                return S_OK;
            }
        }
    }
    return S_FALSE;
}
