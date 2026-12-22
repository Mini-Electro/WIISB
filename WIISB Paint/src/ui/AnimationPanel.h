// Animation editor: transport, frame rate, frame strip with thumbnails, frame operations, onion skin, playback.
// Frames are whole layer stacks (see core/Document.h). Frame operations are undoable; moving between frames and playing are not edits.
#pragma once
#include "ui/AppState.h"
#include <QCheckBox>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QWidget>
#include <functional>

namespace wp {
// Horizontal strip of frame thumbnails: click to go to a frame, drag one onto another to reorder.
class FrameStrip : public QWidget {
    Q_OBJECT
public:
    explicit FrameStrip(QWidget* parent = nullptr);
    void setSession(DocSession* s);
    void invalidate(int frame = -1);          // -1 = every thumbnail
    void relayout();
    static constexpr int kCellW = 96, kCellH = 82;
    QRect cellRect(int i) const { return QRect(i * kCellW, 0, kCellW, kCellH); }
    QSize sizeHint() const override;
signals:
    void frameClicked(int index);
    void frameDropped(int from, int to);
    void menuRequested(int index, const QPoint& globalPos);
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
private:
    int indexAt(const QPoint& p) const;
    void buildNextThumb();
    DocSession* m_s = nullptr;
    QHash<int, QImage> m_thumbs;
    bool m_building = false;
    int m_pressIndex = -1;
    QPoint m_pressPos;
    int m_dropIndex = -1;
    bool m_dragging = false;
};

class AnimationPanel : public QWidget {
    Q_OBJECT
public:
    explicit AnimationPanel(QWidget* parent = nullptr);
    void setSession(DocSession* s);
    void refresh();                    // frame count, current frame, fps, toggles
    void reload() { m_strip->invalidate(); refresh(); }   // after undo/redo or loading: everything may have changed
    void currentFrameEdited();         // the pixels of the current frame changed: redraw its thumbnail
    bool playing() const { return m_playing; }
    int playFrame() const { return m_playFrame; }
    DocSession* session() const { return m_s; }

    // commands (all safe to call when there is nothing to do)
    void turnOn(int fps = 12);
    void turnOff();
    void newFrame();
    void duplicateFrame();
    void deleteFrame();
    void goTo(int index);
    void step(int delta);              // wraps when "Loop" is on
    void togglePlay();
    void play();
    void pause();
    void setFps(int fps);
    void setOnion(bool on);
    void setLoop(bool on);
    QString playbackReport() const { return m_report; }   // e.g. "Played 36 frames in 3.0 s (12.0 fps)"

signals:
    void frameSwitched();                    // the current frame changed: rebuild the canvas and layer list
    void structureEdited(const QString&);    // an undoable change (new/delete/move frame, layer carry...)
    void settingsEdited();                   // fps / loop / onion changed (saved with the project, not undoable)
    void playbackChanged(bool playing);
    void playbackImage(const QImage& img);   // what to show while playing
    void exportRequested();

private:
    void edit(const QString& name, const std::function<bool()>& fn);
    void tick();
    void showPage();
    QImage frameImage(int i);
    void buildPlaybackCache();
    void showMenu(int index, const QPoint& globalPos);

    DocSession* m_s = nullptr;
    QStackedWidget* m_pages;
    FrameStrip* m_strip;
    QScrollArea* m_scroll;
    QToolButton *m_first, *m_prev, *m_play, *m_next, *m_last, *m_onion, *m_loop;
    QToolButton *m_new, *m_dup, *m_del, *m_left, *m_right, *m_export;
    QSpinBox *m_frame, *m_fps, *m_fpsOff;
    QLabel *m_count, *m_info;
    QCheckBox* m_carry;
    QPushButton* m_turnOn;
    bool m_sync = false;

    // playback
    bool m_playing = false;
    QTimer m_timer;
    QElapsedTimer m_clock;
    int m_playFrame = 0, m_startFrame = 0, m_shown = 0, m_lastIndexShown = -1;
    std::vector<QImage> m_cache;
    bool m_cached = false;
    QString m_report;
};
} // namespace wp
