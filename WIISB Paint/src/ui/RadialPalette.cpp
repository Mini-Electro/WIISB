#include "RadialPalette.h"
#include "ui/Icons.h"
#include "ui/Widgets.h"
#include <QCursor>
#include <QDateTime>
#include <QApplication>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <cmath>

namespace wp {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr int kSize = 380;
constexpr double kCentreR = 52, kInnerR = 62, kOuterR = 150, kHueIn = 156, kHueOut = 180;
}

RadialPalette::RadialPalette(QWidget* parent) : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    resize(kSize, kSize);
}

QString RadialPalette::labelFor(const QString& slot) const {
    if (slot.startsWith("brush:")) {
        const BrushPreset* b = AppState::I().brushes().find(slot.mid(6));
        return b ? b->name : slot.mid(6);
    }
    if (slot == "tool:erase") return "Eraser";
    if (slot == "tool:fill") return "Fill";
    if (slot == "tool:smudge") return "Blender";
    if (slot == "tool:eyedrop") return "Eyedropper";
    if (slot == "tool:lasso") return "Lasso";
    if (slot == "tool:selrect") return "Select box";
    return slot.mid(slot.indexOf(':') + 1);
}

void RadialPalette::openAt(const QPoint& g, bool holdStyle) {
    m_hold = holdStyle;
    m_hover = -1;
    m_hoverCentre = false;
    m_openedAt = QDateTime::currentMSecsSinceEpoch();
    QScreen* sc = QGuiApplication::screenAt(g);
    if (!sc) sc = QGuiApplication::primaryScreen();
    const QRect avail = sc->availableGeometry();
    QPoint tl(g.x() - width() / 2, g.y() - height() / 2);
    tl.setX(std::clamp(tl.x(), avail.left(), avail.right() - width() + 1));
    tl.setY(std::clamp(tl.y(), avail.top(), avail.bottom() - height() + 1));
    move(tl);
    show();
    raise();
    setFocus();
    grabKeyboard();
    update();
}
void RadialPalette::dismiss() {
    if (!isVisible()) return;
    hide();
    emit closedWith(QString());
}
void RadialPalette::hideEvent(QHideEvent*) { releaseKeyboard(); }

int RadialPalette::slotAt(const QPoint& p, bool* c, bool* hue) const {
    const double dx = p.x() - centre().x(), dy = p.y() - centre().y();
    const double d = std::hypot(dx, dy);
    if (c) *c = d < kCentreR;
    if (hue) *hue = d >= kHueIn && d <= kHueOut + 6;
    if (d < kInnerR || d > kOuterR) return -1;
    double a = std::atan2(dy, dx) + kPi / 2 + kPi / 8;   // slot 0 is straight up
    while (a < 0) a += 2 * kPi;
    return int(a / (2 * kPi) * 8) % 8;
}

void RadialPalette::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const Theme th = AppState::I().theme();
    const auto& slotList = AppState::I().radialSlots;
    // backdrop
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(th.workspace.red(), th.workspace.green(), th.workspace.blue(), 232));
    p.drawEllipse(centre(), kHueOut + 8, kHueOut + 8);
    // hue ring
    QConicalGradient g(centre(), 90);
    for (int i = 0; i <= 12; ++i) g.setColorAt(i / 12.0, QColor::fromHsvF(std::fmod(i / 12.0, 1.0) * 0.9999, 0.85, 0.95));
    p.setPen(QPen(QBrush(g), kHueOut - kHueIn));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(centre(), (kHueIn + kHueOut) / 2, (kHueIn + kHueOut) / 2);
    // wedges
    for (int i = 0; i < 8; ++i) {
        const double a0 = -90 - 22.5 + i * 45;
        QPainterPath wedge;
        wedge.arcMoveTo(QRectF(centre().x() - kOuterR, centre().y() - kOuterR, kOuterR * 2, kOuterR * 2), -a0);
        wedge.arcTo(QRectF(centre().x() - kOuterR, centre().y() - kOuterR, kOuterR * 2, kOuterR * 2), -a0, -45);
        wedge.arcTo(QRectF(centre().x() - kInnerR, centre().y() - kInnerR, kInnerR * 2, kInnerR * 2), -a0 - 45, 45);
        wedge.closeSubpath();
        const QString slot = i < slotList.size() ? slotList[i] : QString();
        const bool current = (slot.startsWith("brush:") && AppState::I().brushId(BrushKind::Paint) == slot.mid(6)) ||
                             (slot == "tool:erase" && AppState::I().tool() == Tool::Erase);
        QColor fill = th.panel;
        if (i == m_hover) fill = th.panelAlt.lighter(135);
        else if (current) fill = th.panelAlt;
        p.setPen(QPen(i == m_hover ? th.accent : th.border, i == m_hover ? 2.5 : 1));
        p.setBrush(fill);
        p.drawPath(wedge);
        // content: brush sample or tool icon + label
        const double am = (-90 + i * 45) * kPi / 180;
        const QPointF mid(centre().x() + std::cos(am) * (kInnerR + kOuterR) / 2, centre().y() + std::sin(am) * (kInnerR + kOuterR) / 2);
        if (slot.startsWith("tool:")) {
            const QString n = slot.mid(5);
            p.drawPixmap(QRectF(mid.x() - 14, mid.y() - 22, 28, 28).toRect(), drawIcon(n == "erase" ? "eraser" : n, 28, th.text, devicePixelRatioF()));
        } else if (slot.startsWith("brush:")) {
            const BrushPreset* b = AppState::I().brushes().find(slot.mid(6));
            if (b) {
                const QImage s = renderBrushSample(*b, QSize(60, 26), (b->applySuggestedColour && b->suggestColour.isValid()) ? b->suggestColour : AppState::I().fg(),
                                                   th.dark ? QColor(0xf4f1ea) : Qt::white, std::min(b->size, 9.0));
                p.drawImage(QRectF(mid.x() - 30, mid.y() - 24, 60, 26), s);
            }
        }
        QFont f = font();
        f.setPointSizeF(std::max(7.0, f.pointSizeF() * 0.85));
        p.setFont(f);
        p.setPen(th.text);
        p.drawText(QRectF(mid.x() - 36, mid.y() + 6, 72, 16), Qt::AlignCenter, p.fontMetrics().elidedText(labelFor(slot), Qt::ElideRight, 72));
    }
    // centre colour disc (centre cancels)
    p.setPen(QPen(m_hoverCentre ? th.accent : th.border, m_hoverCentre ? 3 : 1.5));
    p.setBrush(AppState::I().fg());
    p.drawEllipse(centre(), kCentreR, kCentreR);
    QFont f = font();
    f.setPointSizeF(std::max(7.0, f.pointSizeF() * 0.8));
    p.setFont(f);
    const QColor fg = AppState::I().fg();
    p.setPen(fg.lightness() > 140 ? QColor(20, 20, 20) : QColor(240, 240, 240));
    p.drawText(QRectF(centre().x() - 40, centre().y() - 10, 80, 20), Qt::AlignCenter, m_hoverCentre ? "Cancel" : "Colour");
    // hue ring marker
    const double ha = (90 - fg.hueF() * 360.0) * kPi / 180;
    if (fg.hueF() >= 0) {
        const double r = (kHueIn + kHueOut) / 2;
        const QPointF hp(centre().x() + std::cos(ha) * r, centre().y() - std::sin(ha) * r);
        p.setPen(QPen(Qt::black, 3)); p.setBrush(Qt::NoBrush); p.drawEllipse(hp, 6, 6);
        p.setPen(QPen(Qt::white, 1.5)); p.drawEllipse(hp, 6, 6);
    }
}

void RadialPalette::mouseMoveEvent(QMouseEvent* e) {
    if (m_draggingHue) {
        const double a = std::atan2(e->position().y() - centre().y(), e->position().x() - centre().x());
        double h = std::fmod((a + kPi / 2) / (2 * kPi) + 1.0, 1.0);
        const QColor c = AppState::I().fg();
        QColor n = QColor::fromHsvF(float(std::clamp(h, 0.0, 0.9999)), std::max(0.35f, float(c.saturationF())), std::max(0.35f, float(c.valueF())));
        AppState::I().setFg(n, false);
        update();
        return;
    }
    bool centreHit = false;
    const int s = slotAt(e->position().toPoint(), &centreHit);
    if (s != m_hover || centreHit != m_hoverCentre) { m_hover = s; m_hoverCentre = centreHit; update(); }
}
void RadialPalette::mousePressEvent(QMouseEvent* e) {
    bool c = false, hue = false;
    const int s = slotAt(e->position().toPoint(), &c, &hue);
    if (hue) { m_draggingHue = true; mouseMoveEvent(e); return; }
    if (c) { dismiss(); return; }
    if (s >= 0) { choose(s); return; }
    dismiss();   // click outside the ring
}
void RadialPalette::mouseReleaseEvent(QMouseEvent*) {
    if (m_draggingHue) {
        m_draggingHue = false;
        AppState::I().setFg(AppState::I().fg(), true);
    }
}
void RadialPalette::releaseHold() {
    // A quick tap behaves like "open and wait for a click". A real hold picks the wedge under the cursor.
    const QPoint local = mapFromGlobal(QCursor::pos());
    bool c = false, hue = false;
    const int s = slotAt(local, &c, &hue);
    const qint64 held = QDateTime::currentMSecsSinceEpoch() - m_openedAt;
    if (held < 220 && !c) { m_hold = false; return; }   // tap: stay open
    if (s >= 0) choose(s);
    else dismiss();
}
void RadialPalette::choose(int slot) {
    const auto& slotList = AppState::I().radialSlots;
    const QString name = slot < slotList.size() ? slotList[slot] : QString();
    hide();
    emit closedWith(name);
}
void RadialPalette::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) { dismiss(); e->accept(); return; }
    QWidget::keyPressEvent(e);
}
} // namespace wp
