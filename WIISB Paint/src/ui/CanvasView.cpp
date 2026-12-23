#include "CanvasView.h"
#include "core/Selection.h"
#include <QBitmap>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <algorithm>
#include <cmath>

namespace wp {
namespace {
constexpr double kMinZoom = 0.01, kMaxZoom = 64.0;
QColor unpremult(u32 p) {
    const int a = pA(p);
    if (a == 0) return QColor(0, 0, 0, 0);
    return QColor(std::min(255, pR(p) * 255 / a), std::min(255, pG(p) * 255 / a), std::min(255, pB(p) * 255 / a), a);
}
} // namespace

CanvasView::CanvasView(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setAttribute(Qt::WA_AcceptTouchEvents, false);   // never require (or react to) finger gestures
    setAttribute(Qt::WA_TabletTracking, true);
    setMinimumSize(200, 150);
    m_flush.setSingleShot(true);
    m_flush.setInterval(0);
    connect(&m_flush, &QTimer::timeout, this, &CanvasView::flushDirty);
    m_holdTimer.setSingleShot(true);
    connect(&m_holdTimer, &QTimer::timeout, this, &CanvasView::holdFired);
    m_toastTimer.setSingleShot(true);
    m_toastTimer.setInterval(1100);
    connect(&m_toastTimer, &QTimer::timeout, this, [this] { m_toast.clear(); update(); });
    m_fillDebounce.setSingleShot(true);
    m_fillDebounce.setInterval(45);
    connect(&m_fillDebounce, &QTimer::timeout, this, [this] { if (m_mode == Mode::Fill) updateFillPreview(PointerEvent()); });
    m_antsTimer.setInterval(120);
    connect(&m_antsTimer, &QTimer::timeout, this, [this] { m_antsPhase += 1.0; if (m_s && m_s->doc && m_s->doc->selection()) update(); });
    m_antsTimer.start();
    QPixmap c(32, 32);
    QPainter p(&c);
    p.fillRect(0, 0, 32, 32, QColor(0xCF, 0xCF, 0xCF));
    p.fillRect(0, 0, 16, 16, QColor(0xEE, 0xEE, 0xEE));
    p.fillRect(16, 16, 16, 16, QColor(0xEE, 0xEE, 0xEE));
    p.end();
    m_checker = c;
    if (InputRouter::instance())
        InputRouter::instance()->registerTarget(this, [this](const PointerEvent& e) { onPointer(e); });
}
CanvasView::~CanvasView() {
    if (InputRouter::instance()) InputRouter::instance()->unregisterTarget(this);
}

void CanvasView::setSession(DocSession* s) {
    if (m_stroke) endStroke(true);
    if (m_s) m_s->view = m_view;
    m_s = s;
    m_composite = QImage();
    m_selOutline = QPainterPath();
    m_outlineFor.reset();
    m_mode = Mode::None;
    m_fillPending = false;
    m_fill = FillState();
    if (m_s) {
        m_view = m_s->view;
        rebuildCompositeFull();
        if (!m_view.fitted) fit();
    }
    update();
    emit viewChanged();
}

// ------------------------------------------------------------------ view transform
QTransform CanvasView::docToWidget() const {
    QTransform t;
    t.translate(width() / 2.0, height() / 2.0);
    if (m_view.mirror) t.scale(-1, 1);
    t.rotate(m_view.rotDeg);
    t.scale(m_view.zoom, m_view.zoom);
    t.translate(-m_view.centerDoc.x(), -m_view.centerDoc.y());
    return t;
}
QTransform CanvasView::widgetToDoc() const { return docToWidget().inverted(); }
double CanvasView::zoomPercent() const { return m_view.zoom * devicePixelRatioF() * 100.0; }
QPointF CanvasView::cursorOrCentre() const { return (m_hoverValid ? m_hover : QPointF(width() / 2.0, height() / 2.0)); }

void CanvasView::panBy(const QPointF& d) {
    const QTransform inv = widgetToDoc();
    const QPointF dd = inv.map(d) - inv.map(QPointF(0, 0));
    m_view.centerDoc -= dd;
    update();
    emit viewChanged();
}
void CanvasView::zoomAt(const QPointF& w, double factor) {
    if (!m_s) return;
    const QPointF d = toDoc(w);
    m_view.zoom = std::clamp(m_view.zoom * factor, kMinZoom, kMaxZoom);
    const QPointF nw = docToWidget().map(d);
    panBy(w - nw);
    m_view.fitted = true;
    update();
    emit viewChanged();
    toast(QString("Zoom %1%").arg(int(zoomPercent() + 0.5)), w);
}
void CanvasView::setZoomPercent(double pct) {
    const double target = pct / 100.0 / devicePixelRatioF();
    zoomAt(cursorOrCentre(), target / m_view.zoom);
}
void CanvasView::fit() {
    if (!m_s || !m_s->doc) return;
    const double zx = (width() - 40.0) / m_s->doc->width(), zy = (height() - 40.0) / m_s->doc->height();
    m_view.zoom = std::clamp(std::min(zx, zy), kMinZoom, kMaxZoom);
    m_view.centerDoc = QPointF(m_s->doc->width() / 2.0, m_s->doc->height() / 2.0);
    m_view.fitted = true;
    update();
    emit viewChanged();
}
void CanvasView::actualPixels() {
    if (!m_s) return;
    zoomAt(cursorOrCentre(), (1.0 / devicePixelRatioF()) / m_view.zoom);
}
void CanvasView::rotateBy(double deg) {
    m_view.rotDeg = std::fmod(m_view.rotDeg + deg, 360.0);
    update();
    emit viewChanged();
}
void CanvasView::resetRotation() { m_view.rotDeg = 0; update(); emit viewChanged(); toast("Rotation reset"); }
void CanvasView::setMirror(bool m) { m_view.mirror = m; update(); emit viewChanged(); }
void CanvasView::toggleMirror() { setMirror(!m_view.mirror); toast(m_view.mirror ? "View mirrored" : "View normal"); }
void CanvasView::resizeEvent(QResizeEvent*) {
    if (m_s && !m_view.fitted) fit();
    emit viewChanged();
}

// ------------------------------------------------------------------ compositing
void CanvasView::rebuildCompositeFull() {
    if (!m_s || !m_s->doc) { m_composite = QImage(); return; }
    const LiveStroke* live = (m_stroke && m_stroke->active()) ? m_stroke->live() : nullptr;
    m_composite = m_s->doc->composite(live);
    rebuildOnion();
}
// Neighbouring frames as faint tinted silhouettes (paper and other "carry" layers left out so they don't tint everything).
void CanvasView::rebuildOnion() {
    m_onionPrev = m_onionNext = QImage();
    if (!m_s || !m_s->doc || !m_s->doc->animated() || !m_s->doc->onionSkin() || m_playLock) return;
    const Document& d = *m_s->doc;
    auto tinted = [&](int frame, QColor c) {
        QImage img = d.compositeFrame(frame, true);
        QPainter p(&img);
        p.setCompositionMode(QPainter::CompositionMode_SourceIn);
        p.fillRect(img.rect(), c);
        return img;
    };
    const int cur = d.currentFrame();
    if (cur > 0) m_onionPrev = tinted(cur - 1, QColor(235, 70, 70));
    if (cur + 1 < d.frameCount()) m_onionNext = tinted(cur + 1, QColor(60, 190, 90));
}
void CanvasView::recomposite(const QRect& docRect) {
    if (!m_s || !m_s->doc) return;
    Document& doc = *m_s->doc;
    if (m_composite.size() != QSize(doc.width(), doc.height())) { rebuildCompositeFull(); update(); return; }
    const QRect r = docRect.intersected(doc.rect());
    if (r.isEmpty()) return;
    const LiveStroke* live = (m_stroke && m_stroke->active()) ? m_stroke->live() : nullptr;
    const int tx0 = r.left() >> kTileShift, tx1 = r.right() >> kTileShift, ty0 = r.top() >> kTileShift, ty1 = r.bottom() >> kTileShift;
    std::vector<u32> buf(kTile * kTile);
    for (int ty = ty0; ty <= ty1; ++ty)
        for (int tx = tx0; tx <= tx1; ++tx) {
            doc.compositeTile(tx, ty, buf.data(), live);
            const int w = std::min(kTile, doc.width() - tx * kTile), h = std::min(kTile, doc.height() - ty * kTile);
            for (int y = 0; y < h; ++y)
                std::copy(buf.begin() + y * kTile, buf.begin() + y * kTile + w, reinterpret_cast<u32*>(m_composite.scanLine(ty * kTile + y)) + tx * kTile);
        }
    const QRectF wr = docToWidget().mapRect(QRectF(r.adjusted(-2, -2, 2, 2)));
    update(wr.toAlignedRect().adjusted(-3, -3, 3, 3));
}
void CanvasView::invalidateAll() { rebuildCompositeFull(); selectionChanged(); update(); }
void CanvasView::invalidateDoc(const QRect& r) { recomposite(r); }
void CanvasView::refreshAfterRestore(const std::vector<uint64_t>& dirty, bool all) {
    if (all || dirty.empty()) { rebuildCompositeFull(); update(); }
    else {
        QRect u;
        for (uint64_t k : dirty) u = u.united(QRect(keyX(k) * kTile, keyY(k) * kTile, kTile, kTile));
        recomposite(u);
    }
    selectionChanged();
}
void CanvasView::flushDirty() {
    if (!m_s) return;
    QRect r = m_pendingDirty;
    m_pendingDirty = QRect();
    if (m_stroke && m_stroke->active()) r = r.united(m_stroke->takeDirty());
    if (!r.isEmpty()) recomposite(r.adjusted(-1, -1, 1, 1));
}
void CanvasView::markEdited(const QString& what) {
    if (!m_s) return;
    m_s->markDirty();
    emit documentEdited(what);
}
void CanvasView::undo() {
    if (!m_s || !m_s->hist || m_stroke) return;
    std::vector<uint64_t> dirty; bool all = false;
    const QString name = m_s->hist->undoName();
    if (m_s->hist->undo(&dirty, &all)) {
        refreshAfterRestore(dirty, all);
        m_s->markDirty();
        emit documentEdited("Undo " + name);
        toast("Undo " + name);
    } else toast("Nothing to undo");
}
void CanvasView::redo() {
    if (!m_s || !m_s->hist || m_stroke) return;
    std::vector<uint64_t> dirty; bool all = false;
    const QString name = m_s->hist->redoName();
    if (m_s->hist->redo(&dirty, &all)) {
        refreshAfterRestore(dirty, all);
        m_s->markDirty();
        emit documentEdited("Redo " + name);
        toast("Redo " + name);
    } else toast("Nothing to redo");
}

// ------------------------------------------------------------------ pointer input
void CanvasView::tabletEvent(QTabletEvent* e) {
    if (InputRouter::instance() && InputRouter::instance()->handleTablet(this, e)) return;
    e->ignore();
}
void CanvasView::mousePressEvent(QMouseEvent* e) {
    setFocus(Qt::MouseFocusReason);
    const bool real = e->source() == Qt::MouseEventNotSynthesized;
    if (e->button() == Qt::RightButton && real) { emit radialRequested(e->globalPosition().toPoint(), true); e->accept(); return; }
    if (e->button() == Qt::MiddleButton && real && m_mode == Mode::None) {
        m_mode = Mode::Pan; m_dragStart = e->position(); m_dragLast = m_dragStart; setCursor(Qt::ClosedHandCursor); e->accept(); return;
    }
    if (InputRouter::instance() && InputRouter::instance()->handleMouse(this, e)) { e->accept(); return; }
    e->ignore();
}
void CanvasView::mouseMoveEvent(QMouseEvent* e) {
    if (m_mode == Mode::Pan && (e->buttons() & Qt::MiddleButton)) {
        panBy(e->position() - m_dragLast); m_dragLast = e->position(); e->accept(); return;
    }
    if (InputRouter::instance() && InputRouter::instance()->handleMouse(this, e)) { e->accept(); return; }
    e->ignore();
}
void CanvasView::mouseReleaseEvent(QMouseEvent* e) {
    if (m_mode == Mode::Pan && e->button() == Qt::MiddleButton) { m_mode = Mode::None; updateCursorShape(); e->accept(); return; }
    if (e->button() == Qt::RightButton && e->source() == Qt::MouseEventNotSynthesized) {
        emit radialRequested(QPoint(-1, -1), true);   // release of a hold gesture
        e->accept();
        return;
    }
    if (InputRouter::instance() && InputRouter::instance()->handleMouse(this, e)) { e->accept(); return; }
    e->ignore();
}
void CanvasView::leaveEvent(QEvent*) {
    if (InputRouter::instance()) InputRouter::instance()->handleLeave(this);
    else { m_hoverValid = false; update(); }
}
void CanvasView::focusOutEvent(QFocusEvent*) {
    // a stroke survives focus moving inside the app (e.g. a dock); losing the whole app finishes it safely
    if (QGuiApplication::applicationState() != Qt::ApplicationActive) endInteractionSafely();
}
bool CanvasView::event(QEvent* e) {
    if (e->type() == QEvent::WindowDeactivate || e->type() == QEvent::Hide) {
        endInteractionSafely();
        m_panHeld = m_rotateHeld = m_eyedropHeld = false;
        if (InputRouter::instance()) InputRouter::instance()->cancelActive("deactivate");
    }
    return QWidget::event(e);
}
void CanvasView::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) { cancelInteraction(); e->accept(); return; }
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && m_fillPending) { applyFillPending(); e->accept(); return; }
    QWidget::keyPressEvent(e);
}
void CanvasView::wheelEvent(QWheelEvent* e) {
    if (!m_s) return;
    const QPointF pos = e->position();
    if (e->modifiers() & Qt::ControlModifier) {
        const int steps = m_wheelZoom.feed(e->angleDelta().y());
        for (int i = 0; i < std::abs(steps); ++i) zoomAt(pos, steps > 0 ? 1.18 : 1.0 / 1.18);
    } else {
        // ordinary wheel scrolls the canvas (Shift = horizontal)
        QPointF d(e->angleDelta().x() / 120.0 * 60.0, e->angleDelta().y() / 120.0 * 60.0);
        if (e->modifiers() & Qt::ShiftModifier) d = QPointF(d.y(), d.x());
        panBy(d);
    }
    e->accept();
}
void CanvasView::setPanHeld(bool on) { m_panHeld = on; updateCursorShape(); }
void CanvasView::setPanSticky(bool on) { m_panSticky = on; updateCursorShape(); toast(on ? "Pan mode (tap Space to leave)" : "Pan mode off"); }
void CanvasView::setRotateHeld(bool on) { m_rotateHeld = on; updateCursorShape(); }
void CanvasView::setEyedropHeld(bool on) { m_eyedropHeld = on; updateCursorShape(); }
void CanvasView::updateCursorShape() {
    if (panMode()) setCursor(m_mode == Mode::Pan ? Qt::ClosedHandCursor : Qt::OpenHandCursor);
    else if (m_rotateHeld) setCursor(Qt::SizeAllCursor);
    else if (m_eyedropHeld || AppState::I().tool() == Tool::Eyedrop) setCursor(Qt::CrossCursor);
    else if (AppState::I().tool() == Tool::Text) setCursor(Qt::IBeamCursor);
    else setCursor(m_hoverValid ? Qt::BlankCursor : Qt::CrossCursor);
}

QRectF CanvasView::cursorRect() const {
    const double d = std::max(24.0, AppState::I().activeSize() * m_view.zoom + 16.0);
    return QRectF(m_hover.x() - d / 2, m_hover.y() - d / 2, d, d);
}

void CanvasView::onPointer(const PointerEvent& e) {
    if (!m_s || !m_s->doc) return;
    if (m_playLock) {     // the animation is playing: touching the canvas stops it (and does not draw)
        if (e.phase == PointerEvent::Down) emit playbackInterrupted();
        return;
    }
    AppState& st = AppState::I();
    const QRectF oldCursor = cursorRect();
    if (e.phase == PointerEvent::Leave) {
        m_hoverValid = false; m_inContact = false;
        update(oldCursor.toAlignedRect());
        return;
    }
    if (e.phase == PointerEvent::Cancel) {
        endInteractionSafely();
        m_inContact = false;
        return;
    }
    m_hover = e.pos;
    m_hoverValid = true;
    const float raw = e.hasPressure ? e.pressure : (e.pen ? st.tablet.noPressurePenValue : st.tablet.mousePressure);
    const float adj = e.hasPressure ? st.tablet.effectiveCurve().eval(raw) : raw;
    m_lastRawPressure = raw; m_lastAdjPressure = adj;
    const bool contact = e.phase == PointerEvent::Down || e.phase == PointerEvent::Move;
    m_inContact = contact;
    emit pressureChanged(raw, adj, contact);
    if (m_radialOpen) { update(oldCursor.toAlignedRect()); return; }

    static bool barrelPrev = false;
    if (e.pen && e.barrel && !barrelPrev && !contact && m_mode == Mode::None) emit radialRequested(mapToGlobal(e.pos.toPoint()), false);
    barrelPrev = e.barrel;

    switch (e.phase) {
    case PointerEvent::Down: {
        // inverted pen / driver eraser end: temporary eraser (never a toggle, so nothing to double-toggle)
        m_eraseOverride = e.eraserEnd;
        m_shiftHeld = QGuiApplication::keyboardModifiers() & Qt::ShiftModifier;
        if (panMode()) { m_mode = Mode::Pan; m_dragStart = e.pos; m_dragLast = e.pos; updateCursorShape(); break; }
        if (m_rotateHeld) {
            m_mode = Mode::Rotate; m_dragStart = e.pos; m_rotAtStart = m_view.rotDeg;
            const QPointF c(width() / 2.0, height() / 2.0);
            m_angleAtStart = std::atan2(e.pos.y() - c.y(), e.pos.x() - c.x());
            break;
        }
        if (m_eyedropHeld || st.tool() == Tool::Eyedrop) { m_mode = Mode::Eyedrop; pickColour(toDoc(e.pos)); break; }
        switch (st.tool()) {
        case Tool::Paint: case Tool::Smudge: case Tool::Erase: beginStroke(e); break;
        case Tool::Fill: beginFill(e); break;
        case Tool::SelRect: case Tool::SelEllipse: case Tool::LassoFill: case Tool::Lasso: {
            const bool lassoLike = st.tool() == Tool::Lasso || st.tool() == Tool::LassoFill;
            m_mode = lassoLike ? Mode::LassoDrag : Mode::SelDrag;
            m_dragStart = toDoc(e.pos); m_dragLast = m_dragStart;
            m_lassoPts.clear(); m_lassoPts << m_dragStart;
            break;
        }
        case Tool::ColourSelect: {
            const QPointF d = toDoc(e.pos);
            const QImage ref = reference(st.sampling == SamplingSource::Composite ? FillSource::Composite : FillSource::CurrentLayer);
            auto s = sel::fromColourRange(ref, int(d.x()), int(d.y()), st.fillOpts.tolerance, true);
            Document& doc = *m_s->doc;
            m_s->hist->begin();
            auto res = sel::combine(doc.selection().get(), *s, (QGuiApplication::keyboardModifiers() & Qt::ShiftModifier) ? sel::Op::Add : st.selOp, doc.width(), doc.height());
            doc.setSelection(res->contentBounds().isEmpty() ? nullptr : std::shared_ptr<const Surface>(res));
            if (m_s->hist->commit("Select by colour")) markEdited("Select by colour");
            selectionChanged();
            m_mode = Mode::Blocked;
            break;
        }
        case Tool::Text: m_mode = Mode::Blocked; emit textRequested(toDoc(e.pos)); break;
        default: m_mode = Mode::Blocked; break;
        }
        break;
    }
    case PointerEvent::Move: {
        switch (m_mode) {
        case Mode::Stroke: continueStroke(e); break;
        case Mode::Pan: panBy(e.pos - m_dragLast); m_dragLast = e.pos; break;
        case Mode::Rotate: {
            const QPointF c(width() / 2.0, height() / 2.0);
            const double a = std::atan2(e.pos.y() - c.y(), e.pos.x() - c.x());
            const double deg = m_rotAtStart + (a - m_angleAtStart) * 180.0 / M_PI * (m_view.mirror ? -1 : 1);
            m_view.rotDeg = std::fmod(deg, 360.0);
            update(); emit viewChanged();
            break;
        }
        case Mode::Eyedrop: pickColour(toDoc(e.pos)); break;
        case Mode::Fill: {
            m_dragLast = e.pos;
            if (std::fabs(e.pos.x() - m_fill.startX) > 5) { m_fill.dragged = true; m_fillDebounce.start(); }
            break;
        }
        case Mode::SelDrag: case Mode::LassoDrag: {
            m_dragLast = toDoc(e.pos);
            if (m_mode == Mode::LassoDrag) m_lassoPts << m_dragLast;
            update();
            break;
        }
        default: break;
        }
        break;
    }
    case PointerEvent::Up: {
        const Mode m = m_mode;
        switch (m) {
        case Mode::Stroke: endStroke(false); break;
        case Mode::Fill: m_mode = Mode::None; finishFill(true); break;
        case Mode::Eyedrop:
            if (st.tool() == Tool::Eyedrop && !m_eyedropHeld) emit toolRestoreRequested();   // pick once, then restore the tool
            break;
        case Mode::SelDrag: case Mode::LassoDrag: {
            QPainterPath path;
            const Tool t = st.tool();
            if (t == Tool::SelRect) path.addRect(QRectF(m_dragStart, m_dragLast).normalized());
            else if (t == Tool::SelEllipse) path.addEllipse(QRectF(m_dragStart, m_dragLast).normalized());
            else if (m_lassoPts.size() > 2) { path.addPolygon(m_lassoPts); path.closeSubpath(); }
            m_mode = Mode::None;
            if (!path.isEmpty() && path.boundingRect().width() > 1 && path.boundingRect().height() > 1) {
                if (t == Tool::LassoFill) {
                    Document& doc = *m_s->doc;
                    const QString reason = doc.blockReason(doc.activeId(), false);
                    Layer* l = doc.active();
                    if (!reason.isEmpty() || !l) toast(reason, e.pos);
                    else {
                        m_s->hist->begin();
                        auto mask = sel::fromPath(doc.width(), doc.height(), path);
                        sel::paintThroughMask(l->pixels, *mask, st.fg().rgb() & 0xFFFFFF, float(st.opacity()), l->alphaLock, doc.selection().get());
                        if (m_s->hist->commit("Lasso fill")) markEdited("Lasso fill");
                        recomposite(path.boundingRect().toAlignedRect().adjusted(-2, -2, 2, 2));
                    }
                } else commitSelectionShape(path);
            }
            m_lassoPts.clear();
            update();
            break;
        }
        default: break;
        }
        m_mode = Mode::None;
        m_eraseOverride = false;
        updateCursorShape();
        break;
    }
    case PointerEvent::Hover: {
        if (m_mode == Mode::Stroke) endStroke(false);   // contact lost without an Up: never leave a line stuck
        if (m_mode != Mode::Fill) m_mode = Mode::None;
        break;
    }
    default: break;
    }
    updateCursorShape();
    update(oldCursor.united(cursorRect()).toAlignedRect());
}

void CanvasView::cancelInteraction() {
    if (m_mode == Mode::Stroke) {
        if (m_shapeActive) { restoreFreehand(); toast("Freehand restored"); return; }
        endStroke(true);
    }
    if (m_mode == Mode::Fill || m_fillPending) { m_fillDebounce.stop(); m_fillPending = false; m_fill = FillState(); m_mode = Mode::None; update(); toast("Fill cancelled"); }
    if (m_mode == Mode::SelDrag || m_mode == Mode::LassoDrag) { m_mode = Mode::None; m_lassoPts.clear(); update(); }
}
void CanvasView::endInteractionSafely() {
    if (m_stroke) endStroke(false);
    if (m_mode == Mode::Fill) { m_fillDebounce.stop(); m_fill = FillState(); m_fillPending = false; }
    m_mode = Mode::None;
    m_lassoPts.clear();
    m_inContact = false;
    updateCursorShape();
    update();
}

// ------------------------------------------------------------------ strokes
void CanvasView::beginStroke(const PointerEvent& e) {
    AppState& st = AppState::I();
    Document& doc = *m_s->doc;
    const bool erase = st.tool() == Tool::Erase || m_eraseOverride;
    const QString reason = doc.blockReason(doc.activeId(), erase);
    if (!reason.isEmpty()) { toast(reason, e.pos); m_mode = Mode::Blocked; return; }
    Layer* L = doc.active();
    BrushPreset brush;
    double size;
    if (erase) {
        if (st.eraseWithCurrentBrush() && st.tool() != Tool::Smudge) { brush = st.paintBrush(); brush.kind = BrushKind::Paint; }
        else brush = *st.brushes().find(st.brushId(BrushKind::Eraser));
        size = st.size(BrushKind::Eraser);
    } else {
        brush = st.currentBrush();
        size = st.activeSize();
    }
    const bool onMask = doc.editMask() && L->hasMask;
    StrokeParams sp;
    sp.brush = brush;
    sp.size = size;
    sp.angleOffset = st.tipAngleOffset();
    sp.stabilisation = st.stabilisation();
    sp.viewScale = m_view.zoom * devicePixelRatioF();
    sp.tabletCurve = st.tablet.effectiveCurve();
    sp.constantPressure = !e.hasPressure;
    sp.fixedPressure = e.pen ? st.tablet.noPressurePenValue : st.tablet.mousePressure;
    StrokeTarget tg;
    tg.layerId = doc.activeId();
    tg.onMask = onMask;
    tg.rgb = st.fg().rgb() & 0xFFFFFF;
    tg.opacity = float(st.opacity() * (erase ? 1.0 : brush.opacity));
    tg.erase = erase;
    m_strokeErase = erase;
    m_stroke = std::make_unique<StrokeSession>(doc, *m_s->hist, sp, tg);
    const QPointF d = toDoc(e.pos);
    InputSample s{d.x(), d.y(), e.hasPressure ? e.pressure : 1.f, e.tMs};
    m_mode = Mode::Stroke;
    m_origRaw.clear();
    m_shapeActive = false;
    m_holdAnchor = e.pos;
    if (st.shapeHold && brush.kind != BrushKind::Smudge) m_holdTimer.start(st.shapeHoldMs);
    m_stroke->begin(s);
    m_pendingDirty = m_pendingDirty.united(m_stroke->takeDirty());
    m_flush.start();
    emit strokeStarted();
}
void CanvasView::continueStroke(const PointerEvent& e) {
    if (!m_stroke) return;
    const QPointF d = toDoc(e.pos);
    if (m_shapeActive) { applyShape(d, QGuiApplication::keyboardModifiers() & Qt::ShiftModifier); return; }
    InputSample s{d.x(), d.y(), e.hasPressure ? e.pressure : 1.f, e.tMs};
    m_stroke->add(s);
    m_pendingDirty = m_pendingDirty.united(m_stroke->takeDirty());
    m_flush.start();
    AppState& st = AppState::I();
    if (st.shapeHold && QLineF(e.pos, m_holdAnchor).length() > 2.5) { m_holdAnchor = e.pos; m_holdTimer.start(st.shapeHoldMs); }
    m_fitPressure = float(std::clamp(double(e.hasPressure ? e.pressure : 1.f), 0.05, 1.0));
}
void CanvasView::endStroke(bool cancelled) {
    m_holdTimer.stop();
    m_flush.stop();
    if (!m_stroke) { m_mode = Mode::None; return; }
    QRect r;
    bool committed = false;
    if (cancelled) { m_stroke->cancel(); r = m_stroke->touched(); }
    else { r = m_stroke->end(); committed = true; }
    const QString what = m_strokeErase ? "Erase" : "Brush stroke";
    m_stroke.reset();
    m_shapeActive = false;
    m_pendingDirty = QRect();
    recomposite(r.adjusted(-2, -2, 2, 2));
    if (committed) markEdited(what);
    m_mode = Mode::None;
    m_eraseOverride = false;
}
void CanvasView::holdFired() {
    if (m_mode != Mode::Stroke || !m_stroke || m_shapeActive) return;
    const auto& raw = m_stroke->engine().rawSamples();
    if (raw.size() < 8) return;
    std::vector<QPointF> pts;
    double len = 0;
    for (size_t i = 0; i < raw.size(); ++i) {
        pts.push_back(QPointF(raw[i].x, raw[i].y));
        if (i) len += QLineF(pts[i - 1], pts[i]).length();
    }
    if (len * m_view.zoom < 70) return;     // dots and short scribbles are ignored
    ShapeFit f = fitShape(pts);             // ordinary slow shading is ignored: a recognisable shape is required
    if (f.type == ShapeFit::None) return;
    m_origRaw = raw;
    m_fit = f; m_fit0 = f;
    m_shapeActive = true;
    m_fitPenStart = pts.back();
    m_fitT0 = raw.back().tMs;
    double ps = 0;
    for (auto& s : raw) ps += s.pressure;
    m_fitPressure = float(std::clamp(ps / raw.size(), 0.1, 1.0));
    applyShape(m_fitPenStart, false);
    static const char* names[] = {"", "Line", "Arc", "Ellipse", "Rectangle"};
    toast(QString("%1 - drag to adjust, Shift constrains, Esc restores").arg(names[f.type]), m_hover);
}
void CanvasView::applyShape(const QPointF& pen, bool shift) {
    if (!m_stroke) return;
    ShapeFit f = m_fit0;
    switch (f.type) {
    case ShapeFit::Line: f.b = pen; break;
    case ShapeFit::Ellipse: case ShapeFit::Rectangle: case ShapeFit::Arc: {
        const double r0 = std::max(1e-6, QLineF(f.center, m_fitPenStart).length());
        const double k = std::clamp(QLineF(f.center, pen).length() / r0, 0.2, 5.0);
        f.rx *= k; f.ry *= k;
        break;
    }
    default: break;
    }
    if (shift) f = constrainShape(f);
    m_fit = f;
    std::vector<QPointF> outline = shapeOutline(f, 1.5);
    std::vector<InputSample> path;
    double t = m_fitT0;
    for (auto& p : outline) path.push_back({p.x(), p.y(), m_fitPressure, t += 2.0});
    const QRect r = m_stroke->replaceWithPath(path, true);
    m_pendingDirty = m_pendingDirty.united(r);
    recomposite(r.adjusted(-2, -2, 2, 2));
}
void CanvasView::restoreFreehand() {
    if (!m_stroke || !m_shapeActive) return;
    const QRect r = m_stroke->replaceWithPath(m_origRaw, false);
    m_shapeActive = false;
    recomposite(r.adjusted(-2, -2, 2, 2));
}

// ------------------------------------------------------------------ eyedropper
void CanvasView::pickColour(const QPointF& d) {
    if (!m_s || !m_s->doc) return;
    AppState& st = AppState::I();
    const int x = int(std::floor(d.x())), y = int(std::floor(d.y()));
    if (!m_s->doc->rect().contains(x, y)) return;
    u32 px;
    if (st.sampling == SamplingSource::Composite) px = reinterpret_cast<const u32*>(m_composite.constScanLine(y))[x];
    else { const Layer* l = m_s->doc->active(); px = l ? l->pixels.pixel(x, y) : 0; }
    if (pA(px) == 0) return;
    QColor c = unpremult(px);
    c.setAlpha(255);
    st.setFg(c, true);
    emit colourPicked(c);
}

// ------------------------------------------------------------------ fill
QImage CanvasView::reference(FillSource src) const {
    Document& doc = *m_s->doc;
    switch (src) {
    case FillSource::Composite: return doc.compositeSource(0, -1);
    case FillSource::Marked: return doc.compositeSource(2, -1);
    default: return doc.compositeSource(1, doc.activeId());
    }
}
void CanvasView::beginFill(const PointerEvent& e) {
    AppState& st = AppState::I();
    Document& doc = *m_s->doc;
    if (m_fillPending) {
        // second tap while a risky fill is previewed: confirm if it is inside the preview, else start over
        const QPointF d = toDoc(e.pos);
        const int x = int(d.x()), y = int(d.y());
        if (m_fill.result.valid() && x >= 0 && y >= 0 && x < m_fill.result.w && y < m_fill.result.h && m_fill.result.region[size_t(y) * m_fill.result.w + x]) {
            applyFillPending();
            m_mode = Mode::Blocked;
            return;
        }
        m_fillPending = false;
        m_fill = FillState();
    }
    const QString reason = doc.blockReason(doc.activeId(), false);
    if (!reason.isEmpty()) { toast(reason, e.pos); m_mode = Mode::Blocked; return; }
    FillSource src = st.fillSource;
    if (src == FillSource::Marked) {
        bool any = false;
        std::function<void(const std::vector<Layer>&)> walk = [&](const std::vector<Layer>& v) { for (auto& l : v) { any = any || l.reference; walk(l.children); } };
        walk(doc.root());
        if (!any) { toast("No reference layer marked - using the current layer", e.pos); src = FillSource::CurrentLayer; }
    }
    m_fill = FillState();
    m_fill.ref = reference(src);
    const QPointF d = toDoc(e.pos);
    m_fill.seed = QPoint(int(std::floor(d.x())), int(std::floor(d.y())));
    m_fill.baseTolerance = st.fillOpts.tolerance;
    m_fill.startX = e.pos.x();
    m_mode = Mode::Fill;
    m_dragLast = e.pos;
    updateFillPreview(e);
}
void CanvasView::updateFillPreview(const PointerEvent&) {
    AppState& st = AppState::I();
    FillOptions o = st.fillOpts;
    if (m_fill.dragged) o.tolerance = std::clamp(m_fill.baseTolerance + int((m_dragLast.x() - m_fill.startX) / 2.5), 0, 255);
    m_fill.result = computeFill(m_fill.ref, m_fill.seed, o, m_s->doc->selection().get());
    m_fill.preview = fillPreview(m_fill.result, st.fg().rgb() & 0xFFFFFF, float(st.opacity()));
    if (m_fill.dragged) toast(QString("Tolerance %1").arg(o.tolerance), m_dragLast);
    update();
}
void CanvasView::finishFill(bool apply) {
    m_fillDebounce.stop();
    if (!apply || !m_fill.result.valid()) { m_fill = FillState(); update(); return; }
    if (m_fill.dragged) updateFillPreview(PointerEvent());
    if (m_fill.result.risky && !m_fill.dragged && !m_fillPending) {
        m_fillPending = true;
        toast("Large fill - tap inside it again or press Enter to apply, Esc cancels");
        update();
        return;
    }
    applyFillPending();
}
void CanvasView::applyFillPending() {
    if (!m_s || !m_fill.result.valid()) { m_fillPending = false; return; }
    AppState& st = AppState::I();
    Document& doc = *m_s->doc;
    Layer* l = doc.active();
    if (!l || !doc.blockReason(doc.activeId(), false).isEmpty()) { m_fillPending = false; m_fill = FillState(); update(); return; }
    m_s->hist->begin();
    if (doc.editMask() && l->hasMask) {
        const bool reveal = luminance(st.fg().red(), st.fg().green(), st.fg().blue()) >= 0.5f;
        const int v = reveal ? 255 : 0;
        const FillResult& r = m_fill.result;
        for (int y = r.bounds.top(); y <= r.bounds.bottom(); ++y)
            for (int x = r.bounds.left(); x <= r.bounds.right(); ++x)
                if (r.region[size_t(y) * r.w + x]) l->mask.setPixel(x, y, pack(v, v, v, v));
    } else {
        applyFill(l->pixels, m_fill.result, st.fg().rgb() & 0xFFFFFF, float(st.opacity()), l->alphaLock, doc.selection().get());
    }
    const QRect r = m_fill.result.bounds;
    if (m_s->hist->commit("Fill")) markEdited("Fill");
    m_fillPending = false;
    m_fill = FillState();
    recomposite(r.adjusted(-2, -2, 2, 2));
    update();
}

// ------------------------------------------------------------------ selection
void CanvasView::commitSelectionShape(const QPainterPath& path) {
    AppState& st = AppState::I();
    Document& doc = *m_s->doc;
    sel::Op op = st.selOp;
    const auto mods = QGuiApplication::keyboardModifiers();
    if ((mods & Qt::ShiftModifier) && (mods & Qt::AltModifier)) op = sel::Op::Intersect;
    else if (mods & Qt::ShiftModifier) op = sel::Op::Add;
    else if (mods & Qt::AltModifier) op = sel::Op::Subtract;
    auto shape = sel::fromPath(doc.width(), doc.height(), path);
    auto res = sel::combine(doc.selection().get(), *shape, op, doc.width(), doc.height());
    if (st.selFeather > 0.4) res = sel::feather(*res, st.selFeather);
    m_s->hist->begin();
    doc.setSelection(res->contentBounds().isEmpty() ? nullptr : std::shared_ptr<const Surface>(res));
    if (m_s->hist->commit("Select")) markEdited("Select");
    selectionChanged();
}
void CanvasView::selectAll() {
    if (!m_s) return;
    Document& doc = *m_s->doc;
    QPainterPath p;
    p.addRect(doc.rect());
    m_s->hist->begin();
    doc.setSelection(std::shared_ptr<const Surface>(sel::fromPath(doc.width(), doc.height(), p)));
    if (m_s->hist->commit("Select all")) markEdited("Select all");
    selectionChanged();
}
void CanvasView::deselect() {
    if (!m_s || !m_s->doc->selection()) return;
    m_s->hist->begin();
    m_s->doc->setSelection(nullptr);
    if (m_s->hist->commit("Deselect")) markEdited("Deselect");
    selectionChanged();
}
void CanvasView::invertSelection() {
    if (!m_s) return;
    Document& doc = *m_s->doc;
    if (!doc.selection()) { toast("Nothing selected"); return; }
    m_s->hist->begin();
    doc.setSelection(std::shared_ptr<const Surface>(sel::invert(doc.selection().get(), doc.width(), doc.height())));
    if (m_s->hist->commit("Invert selection")) markEdited("Invert selection");
    selectionChanged();
}
void CanvasView::rebuildSelectionOutline() {
    m_selOutline = QPainterPath();
    m_outlineFor = m_s && m_s->doc ? m_s->doc->selection() : nullptr;
    if (!m_outlineFor) return;
    const QRect b = m_outlineFor->contentBounds();
    if (b.isEmpty()) return;
    QImage bin(b.size(), QImage::Format_Mono);
    bin.setColorTable({qRgb(255, 255, 255), qRgb(0, 0, 0)});
    bin.fill(0);
    for (int y = 0; y < b.height(); ++y)
        for (int x = 0; x < b.width(); ++x)
            if (pA(m_outlineFor->pixel(b.x() + x, b.y() + y)) >= 128) bin.setPixel(x, y, 1);
    QRegion reg(QBitmap::fromImage(bin));
    QPainterPath p;
    p.addRegion(reg);
    m_selOutline = p.simplified().translated(b.topLeft());
}
void CanvasView::selectionChanged() {
    m_outlineFor.reset();
    update();
}

// ------------------------------------------------------------------ toast + painting
void CanvasView::toast(const QString& text, const QPointF& at) {
    m_toast = text;
    m_toastPos = (at.x() >= 0) ? at : cursorOrCentre();
    m_toastTimer.start();
    update();
}
void CanvasView::showSizeFootprint(bool on) { m_footprint = on; update(); }

bool CanvasView::hasReference() const {
    return m_s && !m_s->bgReferenceImg.isNull() && m_s->bgReferenceOpacity > 0.001f;
}

bool CanvasView::bottomLayerIsOpaque(const Document& doc) {
    if (doc.soloId() >= 0) return false;
    for (const Layer& l : doc.root()) {
        if (!l.visible) continue;
        if (l.isFolder || l.opacity < 0.999f || l.blend != Blend::Normal || (l.hasMask && l.maskEnabled)) return false;
        for (int y = 0; y < 9; ++y)
            for (int x = 0; x < 9; ++x)
                if (pA(l.pixels.pixel(x * (doc.width() - 1) / 8, y * (doc.height() - 1) / 8)) != 255) return false;
        return true;
    }
    return false;
}

void CanvasView::drawReference(QPainter& p, QPainter::CompositionMode mode) const {
    const QSizeF doc(m_s->doc->width(), m_s->doc->height());
    const QSizeF size = QSizeF(m_s->bgReferenceImg.size()).scaled(doc, Qt::KeepAspectRatio);
    const QRectF to(QPointF((doc.width() - size.width()) / 2, (doc.height() - size.height()) / 2), size);
    p.save();
    p.setCompositionMode(mode);
    p.setOpacity(std::clamp(double(m_s->bgReferenceOpacity), 0.0, 1.0));
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(to, m_s->bgReferenceImg);
    p.restore();
}

void CanvasView::paintEvent(QPaintEvent* ev) {
    QPainter p(this);
    p.fillRect(ev->rect(), AppState::I().theme().canvasSurround);
    if (!m_s || !m_s->doc) return;
    const QTransform T = docToWidget();
    const Document& doc = *m_s->doc;
    const QPolygonF poly = T.map(QPolygonF(QRectF(0, 0, doc.width(), doc.height())));
    p.save();   // quiet drop shadow
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 60));
    p.translate(2, 3);
    p.drawPolygon(poly);
    p.restore();
    p.save();
    QPainterPath clip;
    clip.addPolygon(poly);
    p.setClipPath(clip, Qt::IntersectClip);
    p.drawTiledPixmap(rect(), m_checker);
    const double screenScale = m_view.zoom * devicePixelRatioF();
    p.setRenderHint(QPainter::SmoothPixmapTransform, screenScale < 1.5);
    p.setTransform(T, true);
    // Normally the reference goes under the artwork. White paper (or an imported picture) at the bottom would hide it, so
    // there it is multiplied in instead, which on white looks exactly like a picture printed on the paper.
    const bool paper = hasReference() && bottomLayerIsOpaque(doc);
    if (hasReference() && !paper) drawReference(p, QPainter::CompositionMode_SourceOver);
    if (!m_composite.isNull()) p.drawImage(QPoint(0, 0), m_composite);
    if (paper) drawReference(p, QPainter::CompositionMode_Multiply);
    if (!m_onionPrev.isNull() || !m_onionNext.isNull()) {
        p.setOpacity(0.38);
        if (!m_onionPrev.isNull()) p.drawImage(QPoint(0, 0), m_onionPrev);
        if (!m_onionNext.isNull()) p.drawImage(QPoint(0, 0), m_onionNext);
        p.setOpacity(1.0);
    }
    p.restore();
    paintOverlays(p);
}

void CanvasView::paintOverlays(QPainter& p) {
    const QTransform T = docToWidget();
    p.setRenderHint(QPainter::Antialiasing, true);
    Document& doc = *m_s->doc;
    if (!m_fill.preview.isNull() && (m_mode == Mode::Fill || m_fillPending)) {
        p.save();
        p.setTransform(T, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        p.drawImage(QPoint(0, 0), m_fill.preview);
        p.restore();
    }
    if (doc.selection()) {   // marching ants
        if (m_outlineFor != doc.selection()) rebuildSelectionOutline();
        if (!m_selOutline.isEmpty()) {
            const QPainterPath sp = T.map(m_selOutline);
            QPen a(QColor(0, 0, 0, 230), 1.4);
            p.setPen(a); p.setBrush(Qt::NoBrush); p.drawPath(sp);
            QPen b(QColor(255, 255, 255, 240), 1.4, Qt::CustomDashLine);
            b.setDashPattern({4, 4}); b.setDashOffset(m_antsPhase);
            p.setPen(b); p.drawPath(sp);
        }
    }
    if (m_mode == Mode::SelDrag || m_mode == Mode::LassoDrag) {
        QPainterPath path;
        const Tool t = AppState::I().tool();
        if (t == Tool::SelRect) path.addRect(QRectF(m_dragStart, m_dragLast).normalized());
        else if (t == Tool::SelEllipse) path.addEllipse(QRectF(m_dragStart, m_dragLast).normalized());
        else path.addPolygon(m_lassoPts);
        const QPainterPath sp = T.map(path);
        p.setPen(QPen(QColor(0, 0, 0, 230), 2)); p.setBrush(QColor(94, 224, 180, 40)); p.drawPath(sp);
        QPen b(QColor(255, 255, 255, 240), 1.2, Qt::CustomDashLine);
        b.setDashPattern({4, 4}); b.setDashOffset(m_antsPhase);
        p.setPen(b); p.setBrush(Qt::NoBrush); p.drawPath(sp);
    }
    if (m_footprint) {   // live brush footprint while the size control is being dragged
        const double d = AppState::I().activeSize() * m_view.zoom;
        const QPointF c(width() / 2.0, height() / 2.0);
        p.setPen(QPen(QColor(0, 0, 0, 200), 3)); p.setBrush(QColor(128, 128, 128, 60)); p.drawEllipse(c, d / 2, d / 2);
        p.setPen(QPen(QColor(255, 255, 255, 240), 1.2)); p.setBrush(Qt::NoBrush); p.drawEllipse(c, d / 2, d / 2);
    }
    paintBrushCursor(p);
    if (!m_toast.isEmpty()) {
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 1.05);
        p.setFont(f);
        const QFontMetrics fm(f);
        const QRect tr = fm.boundingRect(m_toast).adjusted(-8, -4, 8, 4);
        QPointF at = m_toastPos + QPointF(16, 22);
        QRectF box(at, QSizeF(tr.width(), tr.height()));
        if (box.right() > width() - 4) box.moveRight(width() - 4);
        if (box.bottom() > height() - 4) box.moveBottom(m_toastPos.y() - 16);
        if (box.left() < 4) box.moveLeft(4);
        const Theme th = AppState::I().theme();
        p.setPen(QPen(th.accent, 1));
        p.setBrush(QColor(th.panel.red(), th.panel.green(), th.panel.blue(), 235));
        p.drawRoundedRect(box, 6, 6);
        p.setPen(th.text);
        p.drawText(box, Qt::AlignCenter, m_toast);
    }
}

void CanvasView::paintBrushCursor(QPainter& p) {
    if (!m_hoverValid || m_radialOpen || panMode() || m_rotateHeld) return;
    AppState& st = AppState::I();
    const Tool t = st.tool();
    if (t == Tool::Text) return;   // the I-beam pointer is enough
    const bool brushTool = t == Tool::Paint || t == Tool::Smudge || t == Tool::Erase;
    const CursorStyle style = st.tablet.cursor;
    const QPointF c = m_hover;
    auto edge = [&](const QPainterPath& path, double w) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 215), w + 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));   // dark outer edge
        p.drawPath(path);
        p.setPen(QPen(QColor(255, 255, 255, 240), w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));   // light inner edge
        p.drawPath(path);
    };
    double diamScreen = 0;
    if (brushTool) {
        const BrushPreset* eb = st.brushes().find(st.brushId(BrushKind::Eraser));
        const BrushPreset& b = (t == Tool::Erase && !st.eraseWithCurrentBrush() && eb) ? *eb : st.currentBrush();
        diamScreen = st.activeSize() * m_view.zoom;
        const bool wantOutline = style == CursorStyle::Outline || style == CursorStyle::OutlineDot;
        if (wantOutline && diamScreen >= 3.0) {
            const double rx = diamScreen / 2, ry = std::max(0.8, rx * b.roundness);
            QPainterPath ell;
            if (b.squareTip) ell.addRect(QRectF(-rx, -ry, 2 * rx, 2 * ry));
            else ell.addEllipse(QPointF(0, 0), rx, ry);
            QTransform tr;
            tr.translate(c.x(), c.y());
            double ang = b.angle + st.tipAngleOffset();   // the tip angle as seen on screen: rotation and mirror apply too
            ang = (m_view.mirror ? -ang : ang) + m_view.rotDeg;
            tr.rotate(ang);
            edge(tr.map(ell), 1.1);
        }
    }
    const bool tiny = brushTool && diamScreen < 6.0;   // at tiny sizes a centre marker always stays visible
    const bool wantDot = !brushTool || style == CursorStyle::Dot || style == CursorStyle::OutlineDot || tiny;
    const bool wantCross = !brushTool || style == CursorStyle::Cross || tiny;
    if (wantCross) {
        QPainterPath cross;
        const double r = brushTool ? 7 : 8;
        cross.moveTo(c.x() - r, c.y()); cross.lineTo(c.x() - 2.5, c.y());
        cross.moveTo(c.x() + 2.5, c.y()); cross.lineTo(c.x() + r, c.y());
        cross.moveTo(c.x(), c.y() - r); cross.lineTo(c.x(), c.y() - 2.5);
        cross.moveTo(c.x(), c.y() + 2.5); cross.lineTo(c.x(), c.y() + r);
        edge(cross, 1.0);
    }
    if (wantDot) {
        p.setPen(QPen(QColor(0, 0, 0, 230), 3.4));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, 1.6, 1.6);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 250));
        p.drawEllipse(c, 1.6, 1.6);
    }
}
} // namespace wp
