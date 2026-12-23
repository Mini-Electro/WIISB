// The drawing surface. Owns the view transform (pan/zoom/rotate/mirror, all view-only), turns normalised pointer
// events into strokes, fills, selections and colour picks, and draws the composite plus overlays.
#pragma once
#include "core/Document.h"
#include "core/StrokeSession.h"
#include "ui/AppState.h"
#include <QPainter>
#include <QTimer>
#include <QWidget>
#include <memory>

namespace wp {
class CanvasView : public QWidget {
    Q_OBJECT
public:
    explicit CanvasView(QWidget* parent = nullptr);
    ~CanvasView() override;
    void setSession(DocSession* s);
    DocSession* session() const { return m_s; }

    // ---- view (never touches pixels) ----
    QTransform docToWidget() const;
    QTransform widgetToDoc() const;
    const ViewState& view() const { return m_view; }
    double zoomPercent() const;      // 100 = one document pixel per device pixel
    void zoomAt(const QPointF& widgetPos, double factor);
    void setZoomPercent(double pct);
    void fit();
    void actualPixels();
    void rotateBy(double deg);
    void resetRotation();
    void toggleMirror();
    void setMirror(bool m);
    void panBy(const QPointF& deltaWidget);
    QPointF cursorOrCentre() const;

    // ---- document actions (each is one undo step) ----
    void undo();
    void redo();
    void invalidateAll();
    // Animation: lock drawing while the timeline plays; neighbouring frames shown faintly while drawing (red = before, green = after).
    void setPlaybackLock(bool on) { m_playLock = on; }
    bool playbackLock() const { return m_playLock; }
    bool hasOnionSkin() const { return !m_onionPrev.isNull() || !m_onionNext.isNull(); }
    void showImage(const QImage& img) { m_composite = img; update(); }   // playback frames
    void invalidateDoc(const QRect& r);
    void refreshAfterRestore(const std::vector<uint64_t>& dirty, bool all);

    // ---- interaction ----
    void setPanHeld(bool on);
    void setRotateHeld(bool on);
    void setEyedropHeld(bool on);
    bool panMode() const { return m_panHeld || m_panSticky; }
    void setPanSticky(bool on);
    bool interacting() const { return m_mode != Mode::None; }
    void cancelInteraction();         // Escape / focus loss: restore freehand, drop previews
    void endInteractionSafely();      // finish stroke cleanly (focus loss, unplug)
    void setRadialOpen(bool b) { m_radialOpen = b; }
    void toast(const QString& text, const QPointF& at = QPointF(-1, -1));
    bool shapePreviewActive() const { return m_mode == Mode::Stroke && m_shapeActive; }
    QPointF lastHover() const { return m_hover; }
    bool hoverValid() const { return m_hoverValid; }
    QImage reference(FillSource src) const;
    void applyFillPending();          // Enter confirms a risky fill preview
    bool fillPending() const { return m_fillPending; }
    void selectionChanged();
    void selectAll();
    void deselect();
    void invertSelection();
    void showSizeFootprint(bool on);
    QImage renderedComposite() const { return m_composite; }
    void setCanvasOnly(bool b) { m_canvasOnly = b; }
    bool eraseNow() const { return m_eraseOverride; }

    // ---- test hooks ----
    void pointerForTest(const PointerEvent& e) { onPointer(e); }

signals:
    void playbackInterrupted();   // the pen touched the canvas while the animation was playing
    void viewChanged();
    void documentEdited(const QString& what);   // an undoable edit completed (or undo/redo ran)
    void colourPicked(const QColor& c);
    void pressureChanged(float raw, float adjusted, bool contact);
    void radialRequested(const QPoint& globalPos, bool fromHold);
    void toolRestoreRequested();
    void strokeStarted();
    void textRequested(const QPointF& docPos);   // the text tool was clicked on the picture

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void tabletEvent(QTabletEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void leaveEvent(QEvent*) override;
    void focusOutEvent(QFocusEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    bool event(QEvent*) override;

private:
    enum class Mode { None, Stroke, Pan, Rotate, Eyedrop, Fill, SelDrag, LassoDrag, Blocked };
    void onPointer(const PointerEvent& e);
    void beginStroke(const PointerEvent& e);
    void continueStroke(const PointerEvent& e);
    void endStroke(bool cancelled);
    void flushDirty();
    void recomposite(const QRect& docRect);
    void rebuildCompositeFull();
    void rebuildOnion();
    void fitIfNeeded();
    void holdFired();
    void applyShape(const QPointF& penDoc, bool shift);
    void restoreFreehand();
    void pickColour(const QPointF& docPt);
    void beginFill(const PointerEvent& e);
    void updateFillPreview(const PointerEvent& e);
    void finishFill(bool apply);
    void commitSelectionShape(const QPainterPath& path);
    void paintOverlays(QPainter& p);
    bool hasReference() const;
    static bool bottomLayerIsOpaque(const Document& doc);
    void drawReference(QPainter& p, QPainter::CompositionMode mode) const;
    void paintBrushCursor(QPainter& p);
    QRectF cursorRect() const;
    void updateCursorShape();
    QPointF toDoc(const QPointF& w) const { return widgetToDoc().map(w); }
    void markEdited(const QString& what);
    void rebuildSelectionOutline();

    DocSession* m_s = nullptr;
    ViewState m_view;
    QImage m_composite;
    QImage m_onionPrev, m_onionNext;   // tinted, alpha only
    bool m_playLock = false;
    QPixmap m_checker;
    // interaction
    Mode m_mode = Mode::None;
    bool m_panHeld = false, m_panSticky = false, m_rotateHeld = false, m_eyedropHeld = false;
    bool m_radialOpen = false;
    QPointF m_dragStart, m_dragLast;
    QPointF m_centerAtStart;
    double m_rotAtStart = 0, m_angleAtStart = 0;
    QPointF m_hover;
    bool m_hoverValid = false, m_inContact = false;
    float m_lastRawPressure = 0.f, m_lastAdjPressure = 0.f;
    // stroke
    std::unique_ptr<StrokeSession> m_stroke;
    bool m_strokeErase = false, m_eraseOverride = false;
    QRect m_pendingDirty;
    QTimer m_flush;
    // draw-and-hold
    QTimer m_holdTimer;
    QPointF m_holdAnchor;
    std::vector<InputSample> m_origRaw;
    bool m_shapeActive = false;
    ShapeFit m_fit, m_fit0;
    double m_fitScale0 = 1.0;
    QPointF m_fitPenStart;
    float m_fitPressure = 0.8f;
    double m_fitT0 = 0;
    bool m_shiftHeld = false;
    // fill
    struct FillState {
        QImage ref;
        QPoint seed;
        FillResult result;
        QImage preview;
        int baseTolerance = 0;
        double startX = 0;
        bool dragged = false;
    } m_fill;
    bool m_fillPending = false;
    QTimer m_fillDebounce;
    // selection drag
    QPainterPath m_dragPath;
    QPolygonF m_lassoPts;
    QPainterPath m_selOutline;
    QPainterPath m_selAnts;
    QTimer m_antsTimer;
    double m_antsPhase = 0;
    std::shared_ptr<const Surface> m_outlineFor;
    // toast
    QString m_toast;
    QPointF m_toastPos;
    QTimer m_toastTimer;
    bool m_footprint = false;
    bool m_canvasOnly = false;
    WheelAccumulator m_wheelZoom;
};
} // namespace wp
