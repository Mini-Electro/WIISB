#include "InputRouter.h"
#include <QDateTime>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <algorithm>

namespace wp {
static InputRouter* g_router = nullptr;
double nowMs() {
    static QElapsedTimer t;
    if (!t.isValid()) t.start();
    return t.nsecsElapsed() / 1.0e6;
}
QString InputStatus::summary() const {
    if (!sawPen && !sawMouseOnly) return "Waiting for pen input";
    QString s = QString("Input API: %1").arg(apiName(lastApi));
    if (!device.isEmpty()) s += QString(" - device: %1").arg(device);
    return s;
}
InputRouter::InputRouter(QObject* parent) : QObject(parent) { g_router = this; }
InputRouter::~InputRouter() { if (g_router == this) g_router = nullptr; }
InputRouter* InputRouter::instance() { return g_router; }

void InputRouter::registerTarget(QWidget* w, Handler h) {
    unregisterTarget(w);
    m_targets.push_back({w, std::move(h)});
}
void InputRouter::unregisterTarget(QWidget* w) {
    m_targets.erase(std::remove_if(m_targets.begin(), m_targets.end(), [&](const Target& t) { return t.w.isNull() || t.w == w; }), m_targets.end());
}
InputRouter::Target* InputRouter::find(QWidget* w) {
    for (auto& t : m_targets) if (t.w == w) return &t;
    return nullptr;
}
void InputRouter::resetEvidence() {
    m_status = InputStatus();
    m_varyLow = m_varyHigh = 0;
    emit statusChanged();
}

void InputRouter::note(const PointerEvent& pe, bool contact) {
    m_status.events++;
    m_status.lastEventMs = qint64(pe.tMs);
    m_status.lastApi = pe.api;
    if (!pe.device.isEmpty()) m_status.device = pe.device;
    if (pe.pen) m_status.sawPen = true; else m_status.sawMouseOnly = !m_status.sawPen;
    if (pe.hasPressure) {
        m_status.sawPressureData = true;
        m_status.lastPressure = pe.pressure;
        m_status.lastRaw = pe.rawPressure;
        if (pe.rawMax > 0) m_status.rawMax = pe.rawMax;
        if (contact) {
            if (pe.pressure > 0.02f && pe.pressure < 0.4f) m_varyLow++;
            if (pe.pressure > 0.6f) m_varyHigh++;
            if (m_varyLow > 2 && m_varyHigh > 2) m_status.sawPressureVary = true;
            // any strictly-intermediate readings also count as proof that pressure is analogue
            if (pe.pressure > 0.03f && pe.pressure < 0.97f) m_status.sawPressureVary = m_status.sawPressureVary || (m_varyLow + m_varyHigh > 8);
        }
    }
    m_status.inContact = contact;
    m_status.inRange = pe.phase != PointerEvent::Leave;
    m_status.barrel = pe.barrel;
    m_status.eraserEnd = pe.eraserEnd;
    emit statusChanged();
}

bool InputRouter::dispatch(QWidget* w, PointerEvent pe) {
    Target* t = find(w);
    if (!t || !t->h) return false;
    const bool isDown = pe.phase == PointerEvent::Down;
    const bool isEnd = pe.phase == PointerEvent::Up || pe.phase == PointerEvent::Cancel;
    // --- arbitration: one source per stroke ---
    if (m_cap.active) {
        const bool same = m_cap.api == pe.api && m_cap.id == pe.pointerId && m_cap.w == w;
        if (!same) {
            // a different source while a stroke is in progress: swallow (never double-draw)
            return true;
        }
    } else {
        if (pe.phase == PointerEvent::Move || pe.phase == PointerEvent::Up) {
            // contact without a Down we saw: promote to a Down if it is a genuine contact move, else ignore
            if (pe.phase == PointerEvent::Up) { note(pe, false); return true; }
            return true;
        }
    }
    const qint64 nowI = qint64(nowMs());
    if (pe.pen) m_lastPenMs = nowI;
    if (isDown) {
        m_cap = {true, pe.api, pe.pointerId, w};
        m_varyLow = std::min(m_varyLow, 3); // keep rolling evidence
    }
    note(pe, isDown || (m_cap.active && !isEnd && pe.phase == PointerEvent::Move));
    m_lastEvent = pe;
    m_haveLast = true;
    t->h(pe);
    if (isEnd && m_cap.active) {
        m_cap.active = false;
        emit strokeFinished(pe.api);
    }
    return true;
}

bool InputRouter::handleNativePen(QWidget* top, const QPointF& clientLogical, PointerEvent pe) {
    if (!wantsWindowsInk() || m_blocked) return false;
    // hit test registered targets inside this top-level window, topmost (last registered) first
    QWidget* hit = nullptr;
    if (m_cap.active && m_cap.api == InputApi::WindowsInk && m_cap.w && m_cap.w->window() == top) hit = m_cap.w;
    else {
        for (auto it = m_targets.rbegin(); it != m_targets.rend(); ++it) {
            QWidget* w = it->w;
            if (!w || w->window() != top || !w->isVisible()) continue;
            const QPoint inTop = w->mapTo(top, QPoint(0, 0));
            const QRectF r(inTop, QSizeF(w->size()));
            if (r.contains(clientLogical)) { hit = w; break; }
        }
    }
    if (!hit) return false; // pen is over ordinary UI: Qt handles it
    pe.pos = clientLogical - QPointF(hit->mapTo(top, QPoint(0, 0)));
    return dispatch(hit, pe);
}

static PointerEvent fromMouse(QMouseEvent* e, QWidget* w) {
    PointerEvent pe;
    pe.pos = e->position();
    pe.pen = false;
    pe.hasPressure = false;
    pe.api = InputApi::Mouse;
    pe.mods = e->modifiers();
    pe.buttons = e->buttons();
    pe.tMs = nowMs();
    pe.device = "Mouse";
    Q_UNUSED(w);
    return pe;
}

bool InputRouter::handleMouse(QWidget* w, QMouseEvent* e) {
    // Qt promotes pen input to mouse events: those must never draw a second time.
    const bool synthesized = e->source() != Qt::MouseEventNotSynthesized;
    const qint64 now = qint64(nowMs());
    const bool penRecent = (now - m_lastPenMs) < 450;
    if (synthesized && m_pref != ApiPref::MouseOnly) return true;
    if (penRecent && !(m_cap.active && m_cap.api == InputApi::Mouse) && m_pref != ApiPref::MouseOnly) return true;
    PointerEvent pe = fromMouse(e, w);
    pe.pointerId = 1;
    switch (e->type()) {
    case QEvent::MouseButtonPress:
        if (e->button() != Qt::LeftButton) return false;
        pe.phase = PointerEvent::Down; break;
    case QEvent::MouseMove:
        pe.phase = (e->buttons() & Qt::LeftButton) ? PointerEvent::Move : PointerEvent::Hover; break;
    case QEvent::MouseButtonRelease:
        if (e->button() != Qt::LeftButton) return false;
        pe.phase = PointerEvent::Up; break;
    default: return false;
    }
    pe.pressure = 1.f; // the canvas substitutes the configured fixed mouse pressure
    if (pe.phase == PointerEvent::Move && !m_cap.active) pe.phase = PointerEvent::Hover;
    if (pe.phase == PointerEvent::Hover && m_cap.active) {
        // a move without the button while we think a stroke is active: the release was lost
        PointerEvent up = pe; up.phase = PointerEvent::Up;
        dispatch(w, up);
    }
    return dispatch(w, pe);
}

bool InputRouter::handleTablet(QWidget* w, QTabletEvent* e) {
    if (m_pref == ApiPref::MouseOnly) return false;
    if (m_pref == ApiPref::WindowsInk) { e->accept(); return true; } // Ink path owns pens in this mode
    PointerEvent pe;
    pe.pos = e->position();
    pe.pen = true;
    pe.api = InputApi::QtTablet;
    pe.hasPressure = true;
    pe.pressure = float(std::clamp(e->pressure(), 0.0, 1.0));
    pe.rawPressure = int(pe.pressure * 1000 + 0.5f);
    pe.rawMax = 0;
    pe.eraserEnd = e->pointerType() == QPointingDevice::PointerType::Eraser;
    pe.barrel = e->buttons() & (Qt::RightButton | Qt::MiddleButton);
    pe.tMs = nowMs();
    pe.pointerId = 2;
    pe.mods = e->modifiers();
    pe.device = e->deviceType() == QInputDevice::DeviceType::Stylus ? "Stylus (Qt)" : "Tablet (Qt)";
    m_lastPenMs = qint64(pe.tMs);
    switch (e->type()) {
    case QEvent::TabletPress: pe.phase = PointerEvent::Down; break;
    case QEvent::TabletMove: pe.phase = (e->buttons() & Qt::LeftButton) || pe.pressure > 0 ? (m_cap.active ? PointerEvent::Move : PointerEvent::Hover) : PointerEvent::Hover; break;
    case QEvent::TabletRelease: pe.phase = PointerEvent::Up; break;
    default: return false;
    }
    e->accept();
    if (pe.phase == PointerEvent::Hover && m_cap.active && m_cap.api == InputApi::QtTablet) pe.phase = PointerEvent::Up;
    return dispatch(w, pe);
}

void InputRouter::handleLeave(QWidget* w) {
    Target* t = find(w);
    if (!t) return;
    if (m_cap.active && m_cap.w == w) return; // mouse capture keeps events flowing outside the widget
    PointerEvent pe;
    pe.phase = PointerEvent::Leave;
    pe.api = m_lastEvent.api;
    pe.tMs = nowMs();
    t->h(pe);
}

void InputRouter::cancelActive(const char*) {
    if (!m_cap.active) return;
    Target* t = find(m_cap.w);
    PointerEvent pe = m_lastEvent;
    pe.phase = PointerEvent::Cancel;
    pe.tMs = nowMs();
    m_cap.active = false;
    if (t && t->h) t->h(pe);
    emit strokeFinished(pe.api);
}
} // namespace wp
