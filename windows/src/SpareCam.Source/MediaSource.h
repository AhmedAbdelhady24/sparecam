#pragma once

#include <mfidl.h>
#include <unknwn.h>

HRESULT CreateSpareCamSource(IMFMediaSource** source);
const GUID& SpareCamSourceClsid();
void LockModule();
void UnlockModule();
long ModuleLocks();
