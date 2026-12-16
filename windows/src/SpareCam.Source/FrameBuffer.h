#pragma once

#include <cstdint>
#include <windows.h>

// Local frame bus. See protocol/PROTOCOL.md. Packed so Swift and C# can share it.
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
constexpr DWORD kFrameBytes = 4 * 1024 * 1024;

// Opens the shared ProgramData frame.dat bus if this process does not already hold it.
HRESULT FrameBufferEnsure();

// Copies the latest NV12 frame via coherent file I/O. Returns S_FALSE when no frame has been published.
HRESULT FrameBufferRead(uint8_t* dest, uint32_t destBytes, uint32_t* width, uint32_t* height, uint64_t* ptsUs);

HRESULT FrameBufferWrite(int width, int height, const uint8_t* nv12, int size, int64_t ptsUs);

// True when Ensure fell back to Local\ (Frame Server cannot see that buffer).
bool FrameBufferUsedLocalFallback();

// Absolute path of the shared frame.dat (empty if not open).
const wchar_t* FrameBufferMappedPath();
