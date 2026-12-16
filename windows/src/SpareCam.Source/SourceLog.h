#pragma once

#include <cstdarg>

// Append-only diagnostics under ProgramData\SpareCam\source.log so Ahmed can
// send the file when Teams stays black. Safe to call from app + Frame Server.
void SourceLog(const char* fmt, ...);
void SourceLogW(const wchar_t* fmt, ...);
