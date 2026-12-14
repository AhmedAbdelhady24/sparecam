#pragma once

#include <mfidl.h>
#include <unknwn.h>

HRESULT CreateSpareCamSource(IMFMediaSource** source);
void LockModule();
void UnlockModule();
long ModuleLocks();
