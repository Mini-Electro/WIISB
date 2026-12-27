// Starts COM and Windows Media Foundation for as long as the object lives (both nest safely).
#pragma once
#include <windows.h>
#include <mfapi.h>

namespace wp {
struct MediaFoundation {
    HRESULT com, mf;
    MediaFoundation() : com(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), mf(MFStartup(MF_VERSION)) {}
    ~MediaFoundation() { if (SUCCEEDED(mf)) MFShutdown(); if (SUCCEEDED(com)) CoUninitialize(); }
    bool ok() const { return SUCCEEDED(mf); }
    MediaFoundation(const MediaFoundation&) = delete;
    MediaFoundation& operator=(const MediaFoundation&) = delete;
};
} // namespace wp
