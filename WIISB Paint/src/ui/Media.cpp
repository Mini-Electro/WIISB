#include "ui/Media.h"
#include "core/Sound.h"
#include "ui/MediaFoundation.h"
#include <QDir>
#include <QTransform>
#include <cmath>
#include <cstring>
#include <mfidl.h>
#include <mferror.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

namespace wp {
using Microsoft::WRL::ComPtr;

QStringList videoFilePatterns() { return {"*.mp4", "*.m4v", "*.mov", "*.wmv", "*.avi", "*.mkv", "*.webm"}; }
QStringList soundFilePatterns() {
    return QStringList{"*.mp3", "*.wav", "*.m4a", "*.aac", "*.wma", "*.flac", "*.ogg"} + videoFilePatterns();
}

namespace {
constexpr double kTicks = 10'000'000.0;   // Media Foundation counts in 100 ns
const DWORD kVideo = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
const DWORD kAudio = DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM);

QString hex(HRESULT hr) { return QString("0x%1").arg(quint32(hr), 8, 16, QChar('0')); }

bool fail(QString* error, const QString& why) {
    if (error) *error = why;
    return false;
}

// processing: 0 none, 1 colour conversion, 2 the advanced video processor
HRESULT openReader(const QString& path, DWORD processing, ComPtr<IMFSourceReader>& reader) {
    ComPtr<IMFAttributes> attributes;
    HRESULT hr = MFCreateAttributes(&attributes, 1);
    if (FAILED(hr)) return hr;
    if (processing == 1) attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    if (processing == 2) attributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    return MFCreateSourceReaderFromURL(QDir::toNativeSeparators(path).toStdWString().c_str(), attributes.Get(), &reader);
}

double durationOf(IMFSourceReader* reader) {
    PROPVARIANT v;
    PropVariantInit(&v);
    double s = 0;
    if (SUCCEEDED(reader->GetPresentationAttribute(DWORD(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &v)) && v.vt == VT_UI8)
        s = double(v.uhVal.QuadPart) / kTicks;
    PropVariantClear(&v);
    return s;
}

void seek(IMFSourceReader* reader, double seconds) {
    if (seconds <= 0) return;
    PROPVARIANT v;
    PropVariantInit(&v);
    v.vt = VT_I8;
    v.hVal.QuadPart = LONGLONG(seconds * kTicks);
    reader->SetCurrentPosition(GUID_NULL, v);   // lands on a key frame at or before; the readers skip forward from there
    PropVariantClear(&v);
}

// ---------------------------------------------------------------- video
struct PictureShape {
    UINT32 width = 0, height = 0;   // of the decoded buffer (may be padded)
    LONG stride = 0;
    QRect visible;
    UINT32 parN = 1, parD = 1;      // pixel shape
};

bool shapeOf(IMFSourceReader* reader, PictureShape& s) {
    ComPtr<IMFMediaType> type;
    if (FAILED(reader->GetCurrentMediaType(kVideo, &type))) return false;
    if (FAILED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &s.width, &s.height)) || !s.width || !s.height) return false;
    if (s.width > 16384 || s.height > 16384) return false;
    s.stride = LONG(MFGetAttributeUINT32(type.Get(), MF_MT_DEFAULT_STRIDE, s.width * 4));
    s.visible = QRect(0, 0, int(s.width), int(s.height));
    MFVideoArea area{};
    if (SUCCEEDED(type->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&area), sizeof area, nullptr)) && area.Area.cx > 0 && area.Area.cy > 0)
        s.visible = QRect(area.OffsetX.value, area.OffsetY.value, area.Area.cx, area.Area.cy).intersected(s.visible);
    if (FAILED(MFGetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, &s.parN, &s.parD)) || !s.parN || !s.parD) s.parN = s.parD = 1;
    return !s.visible.isEmpty();
}

QImage pictureOf(IMFSample* sample, const PictureShape& s, int rotation) {
    ComPtr<IMFMediaBuffer> buffer;
    DWORD buffers = 0;
    sample->GetBufferCount(&buffers);
    if (FAILED(buffers == 1 ? sample->GetBufferByIndex(0, &buffer) : sample->ConvertToContiguousBuffer(&buffer))) return {};
    QImage full(int(s.width), int(s.height), QImage::Format_RGB32);
    if (full.isNull()) return {};
    auto copy = [&](const BYTE* first, LONG pitch) {
        for (UINT32 y = 0; y < s.height; ++y) {
            const quint32* in = reinterpret_cast<const quint32*>(first + qint64(pitch) * y);
            quint32* out = reinterpret_cast<quint32*>(full.scanLine(int(y)));
            for (UINT32 x = 0; x < s.width; ++x) out[x] = in[x] | 0xFF000000u;   // the fourth byte of RGB32 is not set
        }
    };
    ComPtr<IMF2DBuffer> flat;
    BYTE* bytes = nullptr;
    LONG pitch = 0;
    if (SUCCEEDED(buffer.As(&flat)) && SUCCEEDED(flat->Lock2D(&bytes, &pitch))) {
        copy(bytes, pitch);              // handles bottom-up pictures: the pitch is negative
        flat->Unlock2D();
    } else {
        DWORD length = 0;
        if (FAILED(buffer->Lock(&bytes, nullptr, &length))) return {};
        const LONG row = s.stride < 0 ? -s.stride : s.stride;
        const bool fits = row >= LONG(s.width * 4) && quint64(row) * s.height <= length;
        if (fits) copy(s.stride < 0 ? bytes + qint64(row) * (s.height - 1) : bytes, s.stride);
        buffer->Unlock();
        if (!fits) return {};
    }
    QImage out = full.copy(s.visible);
    if (s.parN != s.parD)
        out = out.scaled(std::max(1, int(std::llround(double(out.width()) * s.parN / s.parD))), out.height(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    // phones store portrait video lying on its side; this is the clockwise turn that stands it up again
    if (rotation) out = out.transformed(QTransform().rotate(rotation));
    return out.format() == QImage::Format_RGB32 ? out : out.convertToFormat(QImage::Format_RGB32);
}

int rotationOf(IMFSourceReader* reader) {
    ComPtr<IMFMediaType> native;
    if (FAILED(reader->GetNativeMediaType(kVideo, 0, &native))) return 0;
    const UINT32 r = MFGetAttributeUINT32(native.Get(), MF_MT_VIDEO_ROTATION, 0);
    return (r == 90 || r == 180 || r == 270) ? int(r) : 0;
}

// Opens the video stream so that it delivers RGB pictures.
bool openVideo(const QString& path, ComPtr<IMFSourceReader>& reader, QString* error) {
    HRESULT hr = S_OK;
    for (DWORD processing = 1; processing <= 2; ++processing) {   // the advanced converter copes with more formats
        reader.Reset();
        hr = openReader(path, processing, reader);
        if (FAILED(hr)) break;
        ComPtr<IMFMediaType> native, rgb;
        if (FAILED(reader->GetNativeMediaType(kVideo, 0, &native))) return fail(error, "This file has no pictures Windows can read.");
        reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
        reader->SetStreamSelection(kVideo, TRUE);
        MFCreateMediaType(&rgb);
        rgb->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        rgb->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        hr = reader->SetCurrentMediaType(kVideo, nullptr, rgb.Get());
        if (SUCCEEDED(hr)) return true;
    }
    return fail(error, QString("Windows can't decode this video (error %1). Its codec may not be installed.").arg(hex(hr)));
}
} // namespace

bool probeMedia(const QString& path, MediaInfo& out, QString* error) {
    out = {};
    MediaFoundation runtime;
    if (!runtime.ok()) return fail(error, "Windows' video support isn't available on this PC.");
    ComPtr<IMFSourceReader> reader;
    const HRESULT hr = openReader(path, 0, reader);
    if (FAILED(hr)) return fail(error, QString("Windows can't open this file (error %1). The format may not be supported.").arg(hex(hr)));
    ComPtr<IMFMediaType> video, audio;
    out.video = SUCCEEDED(reader->GetNativeMediaType(kVideo, 0, &video));
    out.audio = SUCCEEDED(reader->GetNativeMediaType(kAudio, 0, &audio));
    out.seconds = durationOf(reader.Get());
    if (out.video) {
        UINT32 n = 0, d = 0;
        if (SUCCEEDED(MFGetAttributeRatio(video.Get(), MF_MT_FRAME_RATE, &n, &d)) && d) out.fps = double(n) / d;
    }
    reader.Reset();
    if (out.video) {   // the size that matters is that of a decoded picture
        QString problem;
        const bool read = readVideoFrames(path, 0, 1, 1, [&](int, const QImage& img) { out.width = img.width(); out.height = img.height(); return true; }, &problem);
        if (!read) {
            out.video = false;
            if (!out.audio) return fail(error, problem);
        }
    }
    if (!out.video && !out.audio) return fail(error, "This file has neither pictures nor sound that Windows can read.");
    return true;
}

bool readVideoFrames(const QString& path, double start, double fps, int count,
                     const std::function<bool(int, const QImage&)>& picture, QString* error) {
    if (error) error->clear();
    MediaFoundation runtime;
    if (!runtime.ok()) return fail(error, "Windows' video support isn't available on this PC.");
    ComPtr<IMFSourceReader> reader;
    if (!openVideo(path, reader, error)) return false;
    PictureShape shape;
    if (!shapeOf(reader.Get(), shape)) return fail(error, "The video's picture size could not be read.");
    const int rotation = rotationOf(reader.Get());
    seek(reader.Get(), start);

    struct Decoded { ComPtr<IMFSample> sample; double time = 0; PictureShape shape; };
    bool ended = false;
    auto next = [&](Decoded& out) -> HRESULT {
        out = {};
        while (!ended) {
            DWORD flags = 0;
            LONGLONG ticks = 0;
            ComPtr<IMFSample> sample;
            const HRESULT hr = reader->ReadSample(kVideo, 0, nullptr, &flags, &ticks, &sample);
            if (FAILED(hr)) return hr;
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) shapeOf(reader.Get(), shape);
            if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)) ended = true;
            if (sample) {
                out = {sample, double(ticks) / kTicks, shape};
                return S_OK;
            }
        }
        return S_OK;
    };

    // Resample to the wanted rate: each picture asked for is the last one the video shows at or before that moment.
    Decoded now, ahead;
    HRESULT hr = next(ahead);
    QImage image;
    for (int i = 0; SUCCEEDED(hr) && i < count; ++i) {
        const double at = start + i / fps + 0.001;
        while (SUCCEEDED(hr) && ahead.sample && ahead.time <= at) {
            now = ahead;
            image = {};
            hr = next(ahead);
        }
        if (FAILED(hr)) break;
        if (!now.sample) {   // the first picture starts a moment late
            if (!ahead.sample) return fail(error, "No pictures were found in that part of the video.");
            now = ahead;
            image = {};
        }
        if (image.isNull()) image = pictureOf(now.sample.Get(), now.shape, rotation);
        if (image.isNull()) return fail(error, "A picture in the video could not be decoded.");
        if (!picture(i, image)) return false;
    }
    if (FAILED(hr)) return fail(error, QString("The video could not be read all the way (error %1).").arg(hex(hr)));
    return true;
}

// ---------------------------------------------------------------- audio
bool readAudio(const QString& path, double start, double seconds, std::vector<int16_t>& out, QString* error) {
    out.clear();
    if (error) error->clear();
    MediaFoundation runtime;
    if (!runtime.ok()) return fail(error, "Windows' audio support isn't available on this PC.");
    ComPtr<IMFSourceReader> reader;
    HRESULT hr = openReader(path, 0, reader);
    if (FAILED(hr)) return fail(error, QString("Windows can't open this file (error %1). The format may not be supported.").arg(hex(hr)));
    ComPtr<IMFMediaType> native, pcm;
    if (FAILED(reader->GetNativeMediaType(kAudio, 0, &native))) return fail(error, "This file has no sound.");
    reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    reader->SetStreamSelection(kAudio, TRUE);
    MFCreateMediaType(&pcm);
    pcm->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    pcm->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    pcm->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    pcm->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kSoundRate);
    pcm->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    pcm->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
    pcm->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kSoundRate * 4);
    hr = reader->SetCurrentMediaType(kAudio, nullptr, pcm.Get());
    if (FAILED(hr)) return fail(error, QString("Windows can't convert this sound (error %1).").arg(hex(hr)));
    seek(reader.Get(), start);

    const size_t limit = seconds > 0 ? std::min(kMaxSoundSamples, size_t(std::llround(seconds * kSoundRate))) : kMaxSoundSamples;
    const qint64 first = std::llround(std::max(0.0, start) * kSoundRate);
    bool begun = false;
    while (out.size() / 2 < limit) {
        DWORD flags = 0;
        LONGLONG ticks = 0;
        ComPtr<IMFSample> sample;
        hr = reader->ReadSample(kAudio, 0, nullptr, &flags, &ticks, &sample);
        if (FAILED(hr)) return fail(error, QString("The sound could not be read all the way (error %1).").arg(hex(hr)));
        if (sample) {
            ComPtr<IMFMediaBuffer> buffer;
            BYTE* bytes = nullptr;
            DWORD length = 0;
            if (FAILED(sample->ConvertToContiguousBuffer(&buffer)) || FAILED(buffer->Lock(&bytes, nullptr, &length)))
                return fail(error, "A piece of the sound could not be read.");
            const size_t pairs = length / 4;
            size_t skip = 0;
            if (!begun) {   // drop what lies before the wanted start
                const qint64 at = std::llround(double(ticks) / kTicks * kSoundRate);
                skip = size_t(std::clamp<qint64>(first - at, 0, qint64(pairs)));
            }
            const size_t take = std::min(pairs - skip, limit - out.size() / 2);
            if (take) {
                begun = true;
                const size_t old = out.size();
                out.resize(old + take * 2);
                std::memcpy(out.data() + old, bytes + skip * 4, take * 4);
            }
            buffer->Unlock();
        }
        if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)) break;
    }
    if (out.empty()) return fail(error, "There is no sound in that part of the file.");
    return true;
}
} // namespace wp
