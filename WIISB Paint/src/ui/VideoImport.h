// Turning a video into animation frames: what it would take, and the dialog that asks how.
#pragma once
#include "core/Document.h"
#include "ui/Media.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>

namespace wp {
struct VideoImportParams {
    QString path;
    double start = 0, end = 0;   // seconds; end 0 = to the end of the video
    int fps = 12;
    int longSide = 1280;         // the size of a new animation (never larger than the video)
    bool newProject = true;      // otherwise: after the current frame of the open project
    bool sound = true;           // bring the video's sound as well
};
struct VideoImportPlan {
    int frames = 0, fps = 12;
    QSize canvas, picture;       // picture: how large the video is drawn on the canvas
    qint64 bytes = 0;            // memory the new frames take
    QString problem;             // empty when it can be imported
};
// Every frame is a picture held in memory: at most 2 GB of them, or a quarter of this PC's memory if that is less.
qint64 videoMemoryBudget();
// `into` = the project the frames would be added to (null = a new one). A project with frames keeps its own speed.
VideoImportPlan planVideoImport(const MediaInfo& info, const VideoImportParams& p, const Document* into);

class VideoImportDialog : public QDialog {
public:
    VideoImportDialog(const QString& path, const MediaInfo& info, const Document* current, QWidget* parent = nullptr);
    VideoImportParams params() const;
private:
    void refresh();
    void showPreview();
    QString m_path;
    MediaInfo m_info;
    const Document* m_current;
    QLabel *m_preview, *m_about, *m_summary;
    QDoubleSpinBox *m_from, *m_to;
    QSpinBox* m_fps;
    QComboBox *m_target, *m_size;
    QCheckBox* m_sound;
    QPushButton* m_ok = nullptr;
    QTimer m_previewTimer;
    int m_ownFps = 12;
};
} // namespace wp
