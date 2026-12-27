// Writes MP4 files (H.264 video, AAC sound) with Windows' own encoders.
#pragma once
#include "core/Document.h"
#include <QColor>
#include <QImage>
#include <QString>
#include <QStringList>
#include <functional>

namespace wp {
// A process recording: ten pictures a second (thirty for long recordings), and the last one stays for two seconds.
// progress(done, total) may return false to cancel; a cancelled or failed export leaves no file behind.
bool writeMp4(const QStringList& pictures, const QString& target, QString* error,
              const std::function<bool(int, int)>& progress = {});
// An animation at its own frame rate, with its sounds. A video has no transparency, so frames are laid over `matte`.
// The picture is the canvas, no more than 1920 on its long side.
bool writeAnimationMp4(const Document& doc, const QString& target, const QColor& matte, QString* error,
                       const std::function<bool(int, int)>& progress = {});
QImage readFirstVideoFrame(const QString& path);   // used by the automated check
} // namespace wp
