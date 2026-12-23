#include "ui/VideoWriter.h"
#include <QDir>
#include <QFile>
#include <cstring>
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

namespace wp {
using Microsoft::WRL::ComPtr;
namespace {
constexpr UINT32 kW = 1280, kH = 720, kFps = 30;

struct MediaFoundation {
    HRESULT com, mf;
    MediaFoundation() : com(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), mf(MFStartup(MF_VERSION)) {}
    ~MediaFoundation() { if (SUCCEEDED(mf)) MFShutdown(); if (SUCCEEDED(com)) CoUninitialize(); }
};

HRESULT videoType(IMFMediaType** out, const GUID& subtype) {
    ComPtr<IMFMediaType> t;
    HRESULT hr = MFCreateMediaType(&t);
    if (FAILED(hr)) return hr;
    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    t->SetGUID(MF_MT_SUBTYPE, subtype);
    t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, kW, kH);
    MFSetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, kFps, 1);
    MFSetAttributeRatio(t.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    *out = t.Detach();
    return S_OK;
}
} // namespace

bool writeMp4(const QStringList& pictures, const QString& target, QString* error, const std::function<bool(int, int)>& progress) {
    auto fail = [&](const QString& why) { if (error) *error = why; return false; };
    if (pictures.isEmpty()) return fail("There is nothing recorded yet.");
    MediaFoundation runtime;
    if (FAILED(runtime.mf)) return fail("Windows' video support isn't available on this PC.");
    const std::wstring path = QDir::toNativeSeparators(target).toStdWString();
    bool ok = true, cancelled = false;
    {
        ComPtr<IMFSinkWriter> writer;
        ComPtr<IMFMediaType> out, in;
        DWORD stream = 0;
        HRESULT hr = MFCreateSinkWriterFromURL(path.c_str(), nullptr, nullptr, &writer);
        if (SUCCEEDED(hr)) hr = videoType(&out, MFVideoFormat_H264);
        if (SUCCEEDED(hr)) hr = out->SetUINT32(MF_MT_AVG_BITRATE, 6000000);
        if (SUCCEEDED(hr)) hr = writer->AddStream(out.Get(), &stream);
        if (SUCCEEDED(hr)) hr = videoType(&in, MFVideoFormat_RGB32);
        if (SUCCEEDED(hr)) hr = in->SetUINT32(MF_MT_DEFAULT_STRIDE, kW * 4);   // positive: first row is the top one
        if (SUCCEEDED(hr)) hr = writer->SetInputMediaType(stream, in.Get(), nullptr);
        if (SUCCEEDED(hr)) hr = writer->BeginWriting();

        const int hold = pictures.size() <= 900 ? 3 : 1;
        LONGLONG frame = 0;
        QImage img;
        for (int i = 0; SUCCEEDED(hr) && i < pictures.size(); ++i) {
            if (progress && !progress(i, int(pictures.size()))) { cancelled = true; break; }
            QImage next(pictures[i]);
            if (!next.isNull()) img = next.convertToFormat(QImage::Format_RGB32);
            if (img.isNull()) continue;
            if (img.size() != QSize(kW, kH)) img = img.scaled(kW, kH);
            ComPtr<IMFMediaBuffer> buffer;
            hr = MFCreateMemoryBuffer(kW * kH * 4, &buffer);
            BYTE* bytes = nullptr;
            if (SUCCEEDED(hr)) hr = buffer->Lock(&bytes, nullptr, nullptr);
            if (FAILED(hr)) break;
            for (UINT32 y = 0; y < kH; ++y) std::memcpy(bytes + y * kW * 4, img.constScanLine(int(y)), kW * 4);
            buffer->Unlock();
            buffer->SetCurrentLength(kW * kH * 4);
            const int copies = i + 1 == pictures.size() ? hold + int(kFps) * 2 : hold;
            for (int k = 0; SUCCEEDED(hr) && k < copies; ++k, ++frame) {
                ComPtr<IMFSample> sample;
                hr = MFCreateSample(&sample);
                if (FAILED(hr)) break;
                sample->AddBuffer(buffer.Get());
                sample->SetSampleTime(frame * 10000000LL / kFps);
                sample->SetSampleDuration(10000000LL / kFps);
                hr = writer->WriteSample(stream, sample.Get());
            }
        }
        if (SUCCEEDED(hr) && !cancelled) hr = writer->Finalize();
        ok = SUCCEEDED(hr) && !cancelled;
        if (FAILED(hr) && error) *error = QString("Windows could not write the video (error 0x%1).").arg(quint32(hr), 8, 16, QChar('0'));
    }
    if (!ok) QFile::remove(target);
    if (cancelled && error) error->clear();
    return ok;
}

QImage readFirstVideoFrame(const QString& file) {
    MediaFoundation runtime;
    if (FAILED(runtime.mf)) return {};
    ComPtr<IMFAttributes> attributes;
    ComPtr<IMFSourceReader> reader;
    ComPtr<IMFMediaType> type;
    MFCreateAttributes(&attributes, 1);
    attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    const DWORD video = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    if (FAILED(MFCreateSourceReaderFromURL(QDir::toNativeSeparators(file).toStdWString().c_str(), attributes.Get(), &reader))) return {};
    MFCreateMediaType(&type);
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    if (FAILED(reader->SetCurrentMediaType(video, nullptr, type.Get()))) return {};
    for (int tries = 0; tries < 10; ++tries) {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        if (FAILED(reader->ReadSample(video, 0, nullptr, &flags, nullptr, &sample))) return {};
        if (!sample) continue;
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMF2DBuffer> flat;
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) return {};
        BYTE* bytes = nullptr;
        DWORD length = 0;
        if (FAILED(buffer->Lock(&bytes, nullptr, &length))) return {};
        ComPtr<IMFMediaType> now;
        reader->GetCurrentMediaType(video, &now);
        UINT32 w = 0, h = 0;
        MFGetAttributeSize(now.Get(), MF_MT_FRAME_SIZE, &w, &h);
        const LONG stride = LONG(MFGetAttributeUINT32(now.Get(), MF_MT_DEFAULT_STRIDE, w * 4));
        QImage out(int(w), int(h), QImage::Format_RGB32);
        const LONG row = stride < 0 ? -stride : stride;
        if (w && h && DWORD(row) * h <= length)
            for (UINT32 y = 0; y < h; ++y) std::memcpy(out.scanLine(int(y)), bytes + row * (stride < 0 ? h - 1 - y : y), w * 4);
        buffer->Unlock();
        return out.copy(0, 0, kW, kH);   // the decoder may pad the height
    }
    return {};
}
} // namespace wp
