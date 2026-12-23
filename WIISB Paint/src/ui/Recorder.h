// Records how a picture or animation is made. Each time something visible changes, one composed frame (the artwork,
// the layer list, the reference pictures and the animation frames) is saved as a numbered JPEG in the recording's folder.
#pragma once
#include "ui/AppState.h"
#include <QDialog>
#include <QHash>
#include <QImage>
#include <QStringList>

namespace wp {
constexpr int kRecordW = 1280, kRecordH = 720;

class Recorder {
public:
    static QString rootDir();
    static QStringList frames(const QString& dir);              // the saved pictures, oldest first
    static QString rememberedFor(const QString& projectPath);   // folder of a saved project's recording, or empty
    static void remember(const QString& projectPath, const QString& dir);

    void start(DocSession* s);                                  // a new, empty recording
    void resume(DocSession* s, const QString& dir);
    // Adds a picture if anything changed since the last one. artwork = the composite the canvas is showing.
    bool capture(DocSession* s, const QImage& artwork, const QStringList& references);
    void forgetThumbnails() { m_thumbs.clear(); }               // after undo / redo, which can change any layer
    void release(DocSession* s);                                // project closed: an empty recording is thrown away

private:
    QImage compose(DocSession* s, const QImage& artwork, const QStringList& references);
    QImage cached(const QString& key, bool refresh, const std::function<QImage()>& make);
    QHash<QString, QImage> m_thumbs;
    QHash<QString, int> m_frameCounts;
};

// Plays a recording inside the app.
class RecordingDialog : public QDialog {
public:
    RecordingDialog(const QStringList& frames, QWidget* parent);
    bool exportWanted() const { return m_export; }
private:
    bool m_export = false;
};
} // namespace wp
