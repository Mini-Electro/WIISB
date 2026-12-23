// Turns recorded pictures into an MP4 (H.264) with Windows' own encoder.
#pragma once
#include <QImage>
#include <QString>
#include <QStringList>
#include <functional>

namespace wp {
// Ten pictures a second (thirty for long recordings), and the last one stays for two seconds.
// progress(done, total) may return false to cancel; a cancelled or failed export leaves no file behind.
bool writeMp4(const QStringList& pictures, const QString& target, QString* error,
              const std::function<bool(int, int)>& progress = {});
QImage readFirstVideoFrame(const QString& path);   // used by the automated check
} // namespace wp
