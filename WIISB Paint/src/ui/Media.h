// Reading video and audio files with Windows' own decoders (Media Foundation). Which formats work depends on the PC:
// MP4, MOV, M4V, WMV, AVI, MP3, WAV, M4A, AAC, WMA and FLAC are normally there; MKV and WebM depend on their codecs.
#pragma once
#include <QImage>
#include <QString>
#include <QStringList>
#include <cstdint>
#include <functional>
#include <vector>

namespace wp {
struct MediaInfo {
    bool video = false, audio = false;
    int width = 0, height = 0;    // as it should be shown (after rotation and pixel shape)
    double fps = 0;
    double seconds = 0;
};
QStringList videoFilePatterns();  // "*.mp4", ...
QStringList soundFilePatterns();  // audio files, and videos (their sound can be used)

bool probeMedia(const QString& path, MediaInfo& out, QString* error);
// Takes `count` pictures, 1/fps seconds apart, starting `start` seconds in, and hands each to `picture` (opaque RGB32).
// Returning false from it stops; the function then returns false with an empty error.
bool readVideoFrames(const QString& path, double start, double fps, int count,
                     const std::function<bool(int, const QImage&)>& picture, QString* error);
// The sound of an audio or video file from `start` seconds, at most `seconds` long (0 = to the end, up to the longest
// clip a project takes), as 48 kHz stereo 16-bit.
bool readAudio(const QString& path, double start, double seconds, std::vector<int16_t>& out, QString* error);
} // namespace wp
