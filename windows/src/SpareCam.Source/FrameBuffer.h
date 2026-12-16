#pragma once

#include <cstdint>
#include <windows.h>

// Cross-session frame bus (BestCam / qBlank pattern):
// Frame Server (session 0, Local Service) creates Global\ mapping + ready event with an
// explicit DACL. The user app opens them and publishes NV12 into a 3-slot seqlock ring.

#pragma pack(push, 1)
struct FrameHeader {
    uint32_t magic;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint64_t frameIndex;
    uint64_t ptsUs;
    uint32_t flags;
    uint32_t payloadBytes;
};
#pragma pack(pop)

static_assert(sizeof(FrameHeader) == 40, "SpareCam frame header must be 40 bytes");

constexpr uint32_t kFrameMagic = 0x4D435053;
constexpr uint32_t kFrameFlagActive = 1;
constexpr uint32_t kRingVersion = 2;
constexpr uint32_t kRingSlots = 3;
// Max NV12 payload per slot (1080p).
constexpr DWORD kSlotPayloadBytes = 1920 * 1080 * 3 / 2;
constexpr DWORD kSlotBytes = sizeof(FrameHeader) + 8 /*seq*/ + kSlotPayloadBytes;
constexpr DWORD kRingBytes = 256 /*control*/ + kRingSlots * kSlotBytes;

// Legacy alias used by MediaSource scratch sizing.
constexpr DWORD kFrameBytes = kSlotPayloadBytes + sizeof(FrameHeader);

// Attribute GUID written on IMFVirtualCamera so Frame Server knows the owning user SID.
const GUID& SpareCamUserSidAttribute();

// Publisher (user session): remember SID and open Global\ objects created by Frame Server.
void FrameBufferSetUserSid(const wchar_t* sid);
HRESULT FrameBufferEnsurePublisher();

// Frame Server (session 0): create Global\SpareCam_Frames_<sid> + ready event with DACL.
HRESULT FrameBufferEnsureServer(const wchar_t* userSid);

// Opens whichever side is appropriate (server if session 0, else publisher open).
HRESULT FrameBufferEnsure();

// Copies the newest complete NV12 frame. Returns S_FALSE when no frame has been published.
HRESULT FrameBufferRead(uint8_t* dest, uint32_t destBytes, uint32_t* width, uint32_t* height, uint64_t* ptsUs);

HRESULT FrameBufferWrite(int width, int height, const uint8_t* nv12, int size, int64_t ptsUs);

bool FrameBufferUsedLocalFallback();

// Mapping name currently in use (empty if not open).
const wchar_t* FrameBufferMappedPath();

// True when this process created the Global\ objects (Frame Server).
bool FrameBufferIsServerOwner();
