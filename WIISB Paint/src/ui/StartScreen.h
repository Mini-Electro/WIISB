// The start-up menu: an animated overlay that covers the main window until you pick something to work on.
// It is one custom-painted widget driven by one clock, so every movement is time-based and stays smooth.
#pragma once
#include "ui/Dialogs.h"
#include <QElapsedTimer>
#include <QImage>
#include <QPixmap>
#include <QStringList>
#include <QTimer>
#include <QWidget>
#include <vector>

namespace wp {
class StartScreen : public QWidget {
    Q_OBJECT
public:
    enum class Act { NewPicture, NewAnimation, Open, Draw, Preset, Recent, ShowAtStartup };

    explicit StartScreen(QWidget* parent);
    // recentFiles: existing project files, newest first. hasProject: a picture is already open behind the menu.
    void showMenu(const QStringList& recentFiles, bool hasProject, bool showAtStartup);
    void leave();                                  // animate out, then hide and emit closed()
    bool isActive() const { return m_active; }     // shown and not already on the way out

    // ---- automation / tests ----
    int itemCount() const { return int(m_items.size()); }
    int indexOf(Act a, int n = 0) const;           // n-th item of that kind, or -1
    QRect itemRect(int i) const;                   // where it is on screen right now (widget coordinates)
    QString itemTitle(int i) const;
    float hoverAmount(int i) const;
    bool introFinished() const;
    bool thumbnailsLoaded() const;
    bool showAtStartup() const { return m_showAtStartup; }
    bool animationsEnabled() const { return m_animate; }
    void setAnimationsEnabled(bool on) { m_animate = on; }
    double meanPaintMs() const { return m_paintCount ? m_paintTotalMs / m_paintCount : 0.0; }
    double worstPaintMs() const { return m_paintWorstMs; }
    int paintCount() const { return m_paintCount; }
    void resetPaintStats() { m_paintTotalMs = m_paintWorstMs = 0; m_paintCount = 0; }
    int leaveFrames() const { return m_leaveFrames; }   // frames drawn during the last exit animation

signals:
    void newPictureRequested();
    void newAnimationRequested();
    void openRequested();
    void drawRequested();                          // "just start drawing" / "back to my picture" / Esc
    void presetRequested(const wp::NewDocParams& p);
    void recentRequested(const QString& path);
    void showAtStartupChanged(bool on);
    void closed();                                 // the exit animation has finished

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    bool focusNextPrevChild(bool next) override;
    void resizeEvent(QResizeEvent*) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    struct Item {
        Act act = Act::Draw;
        QRectF r;                    // layout coordinates (before scrolling)
        QString title, sub, icon, path;
        NewDocParams preset;
        double delay = 0;            // intro stagger, seconds
        float hover = 0, press = 0;
        QImage thumb;
        double thumbAt = -1;         // when the thumbnail arrived (for its fade-in)
        bool thumbDone = false;
        QPixmap cache;              // the card drawn once; redrawn only when its look changes
        quint64 cacheKey = 0;
    };
    struct Label { QString text; QPointF pos; double delay = 0; };

    void relayout();
    void tick();
    void activate(int i);
    int hitTest(const QPointF& p) const;
    void setFocusItem(int i);
    double appear(double delay) const;          // 0..1 eased intro progress
    double s() const;                           // interface scale
    void paintBackground(QPainter& p);
    void paintRibbons(QPainter& p);
    void paintHeader(QPainter& p);
    void paintItem(QPainter& p, int i);
    void drawCard(QPainter& p, const Item& it, int i);   // one card at its layout position, no motion
    QRect dirtyRect(const Item& it) const;               // everything a card can touch, in widget coordinates
    QRegion ribbonRegion() const;
    void loadThumbnails();

    std::vector<Item> m_items;
    std::vector<Label> m_labels;
    QStringList m_recent;
    bool m_hasProject = false, m_showAtStartup = true;
    bool m_active = false, m_leaving = false, m_animate = true;
    int m_hover = -1, m_press = -1, m_focus = -1;
    double m_scroll = 0, m_scrollTarget = 0, m_maxScroll = 0;
    double m_t = 0;                  // seconds since shown (drives the intro)
    double m_ambient = 0;            // seconds of background motion (pauses when the window is not active)
    double m_leaveT = 0;
    QPointF m_headerPos;
    QPixmap m_bg, m_snapshot, m_under, m_logo;   // m_under: the editor, pictured once for the exit
    QTimer m_timer;
    QElapsedTimer m_clock;
    int m_generation = 0;            // drops thumbnails that arrive for an older showing
    double m_paintTotalMs = 0, m_paintWorstMs = 0;
    int m_paintCount = 0, m_leaveFrames = 0;
    double m_ambientDrawn = 0;
};
} // namespace wp
