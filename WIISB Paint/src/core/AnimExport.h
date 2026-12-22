// Animation export: animated GIF and PNG sequences. No GUI dependencies.
#pragma once
#include "core/Document.h"
#include "core/ProjectIO.h"
#include <QColor>
#include <QImage>
#include <vector>

namespace wp {
struct GifOptions {
    int fps = 12;
    bool loop = true;
    QColor matte;          // invalid = keep transparency (one transparent colour, no partial alpha: a GIF limit)
};
// Delay of each frame in hundredths of a second. GIF can only store whole hundredths, so the delays are spread so that
// the average rate is exact (24 fps becomes 4,4,5,4,4,5,... not a steady 4). Never below 2: browsers treat 0 and 1 as 10.
std::vector<int> gifDelays(int frames, int fps);
// Highest rate a GIF can really play at (50 fps = 2 hundredths per frame).
constexpr int kGifMaxFps = 50;

// frames: premultiplied ARGB32 images of equal size. One shared 256-colour palette is made from all frames.
QByteArray encodeGif(const std::vector<QImage>& frames, const GifOptions& opt, QString* error = nullptr);
IOResult exportGif(const Document& doc, const QString& path, const GifOptions& opt);
// Writes <folder>/<base>_0001.png ... and returns the paths. Existing files with those names are replaced.
IOResult exportPngSequence(const Document& doc, const QString& folder, const QString& base, QStringList* written = nullptr);
} // namespace wp
