#include "Icons.h"
#include <QBuffer>
#include <QFile>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <cmath>

namespace wp {
namespace {
void line(QPainter& p, double x0, double y0, double x1, double y1) { p.drawLine(QPointF(x0, y0), QPointF(x1, y1)); }

// all icons are drawn on a 24x24 grid
void paintGlyph(QPainter& p, const QString& n, const QColor& c) {
    QPen pen(c, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    if (n == "brush") {
        QPainterPath b; b.moveTo(19.5, 3.5); b.lineTo(20.5, 4.5); b.lineTo(11, 14); b.lineTo(9.5, 12.5); b.closeSubpath();
        p.drawPath(b);
        QPainterPath t; t.moveTo(9.3, 13.2); t.cubicTo(6, 13, 6, 17.5, 3.5, 20); t.cubicTo(8.5, 20.5, 12.5, 18.5, 11.2, 14.2); p.drawPath(t);
    } else if (n == "eraser") {
        QPainterPath e; e.moveTo(4, 15); e.lineTo(13.5, 5.5); e.lineTo(19.5, 11.5); e.lineTo(11.5, 19.5); e.lineTo(7.5, 19.5); e.closeSubpath();
        p.drawPath(e); line(p, 9, 10, 15, 16); line(p, 11.5, 19.5, 20, 19.5);
    } else if (n == "smudge") {
        QPainterPath s; s.moveTo(5, 18); s.cubicTo(5, 10, 10, 6, 14, 6); s.cubicTo(18, 6, 19.5, 9, 18, 12); s.cubicTo(16, 16, 10, 18, 5, 18);
        p.drawPath(s); line(p, 4, 21, 13, 21); line(p, 14.5, 10.5, 9, 13.5);
    } else if (n == "fill") {
        QPainterPath b; b.moveTo(6, 11); b.lineTo(12, 5); b.lineTo(18, 11); b.lineTo(12, 17); b.closeSubpath(); p.drawPath(b);
        line(p, 9, 8, 15, 14); p.setBrush(c); p.drawEllipse(QPointF(19.5, 17.5), 1.8, 2.4);
    } else if (n == "eyedrop") {
        QPainterPath d; d.moveTo(15.5, 4.5); d.lineTo(19.5, 8.5); d.lineTo(17, 11); d.lineTo(13, 7); d.closeSubpath(); p.drawPath(d);
        line(p, 14, 9, 7, 16); line(p, 7, 16, 6, 19.5); line(p, 6, 19.5, 9.5, 18.5); line(p, 9.5, 18.5, 16, 12);
    } else if (n == "selrect") {
        pen.setStyle(Qt::DashLine); pen.setWidthF(1.6); p.setPen(pen); p.drawRect(QRectF(4.5, 6.5, 15, 11));
    } else if (n == "selellipse") {
        pen.setStyle(Qt::DashLine); p.setPen(pen); p.drawEllipse(QRectF(4, 5.5, 16, 13));
    } else if (n == "lasso") {
        pen.setStyle(Qt::DashLine); p.setPen(pen);
        QPainterPath l; l.moveTo(5, 12); l.cubicTo(3, 6, 14, 3, 18, 7); l.cubicTo(22, 11, 14, 17, 9.5, 16.5); p.drawPath(l);
        p.setPen(QPen(c, 1.7, Qt::SolidLine, Qt::RoundCap)); line(p, 9.5, 16.5, 8, 21);
    } else if (n == "lassofill") {
        QPainterPath l; l.moveTo(5, 11); l.cubicTo(3, 5, 14, 3, 18, 7); l.cubicTo(22, 11, 14, 17, 8, 15); l.closeSubpath();
        p.setBrush(QColor(c.red(), c.green(), c.blue(), 90)); p.drawPath(l);
    } else if (n == "wand") {
        line(p, 5, 19, 14, 10); line(p, 14, 4, 14, 7); line(p, 19, 9, 16.5, 9); line(p, 17.5, 5.5, 15.8, 7.2); line(p, 10.2, 5.5, 12, 7.2);
        p.setBrush(c); p.drawEllipse(QPointF(14.5, 9.5), 1.2, 1.2);
    } else if (n == "text") {
        line(p, 5, 5, 19, 5); line(p, 5, 5, 5, 8); line(p, 19, 5, 19, 8); line(p, 12, 5, 12, 19); line(p, 9, 19, 15, 19);
    } else if (n == "transform") {
        p.drawRect(QRectF(6.5, 6.5, 11, 11));
        p.setBrush(c);
        for (double x : {6.5, 17.5}) for (double y : {6.5, 17.5}) p.drawRect(QRectF(x - 1.8, y - 1.8, 3.6, 3.6));
    } else if (n == "hand") {
        QPainterPath h; h.moveTo(8, 20); h.cubicTo(5, 17, 4.5, 13, 6, 12); h.lineTo(8, 14); h.lineTo(8, 6); h.lineTo(10, 6); h.lineTo(10, 11);
        h.lineTo(10, 4.5); h.lineTo(12, 4.5); h.lineTo(12, 11); h.lineTo(12.5, 6); h.lineTo(14.5, 6); h.lineTo(14.5, 12); h.lineTo(16, 8.5); h.lineTo(18, 9.5);
        h.cubicTo(18.5, 14, 17, 18, 15, 20); h.closeSubpath(); p.drawPath(h);
    } else if (n == "undo") {
        QPainterPath u; u.moveTo(9, 6); u.lineTo(4.5, 10.5); u.lineTo(9, 15); p.drawPath(u);
        QPainterPath a; a.moveTo(5, 10.5); a.lineTo(14, 10.5); a.cubicTo(18, 10.5, 19.5, 13, 19.5, 15.5); a.cubicTo(19.5, 18, 17.5, 19.5, 15, 19.5); p.drawPath(a);
    } else if (n == "redo") {
        QPainterPath u; u.moveTo(15, 6); u.lineTo(19.5, 10.5); u.lineTo(15, 15); p.drawPath(u);
        QPainterPath a; a.moveTo(19, 10.5); a.lineTo(10, 10.5); a.cubicTo(6, 10.5, 4.5, 13, 4.5, 15.5); a.cubicTo(4.5, 18, 6.5, 19.5, 9, 19.5); p.drawPath(a);
    } else if (n == "layer_add") {
        QPainterPath l; l.moveTo(12, 4.5); l.lineTo(20, 9); l.lineTo(12, 13.5); l.lineTo(4, 9); l.closeSubpath(); p.drawPath(l);
        line(p, 4, 13, 12, 17.5); line(p, 12, 17.5, 20, 13); line(p, 18, 17, 18, 22); line(p, 15.5, 19.5, 20.5, 19.5);
    } else if (n == "folder") {
        QPainterPath f; f.moveTo(3.5, 7); f.lineTo(9.5, 7); f.lineTo(11.5, 9); f.lineTo(20.5, 9); f.lineTo(20.5, 18.5); f.lineTo(3.5, 18.5); f.closeSubpath(); p.drawPath(f);
    } else if (n == "clip") {
        p.drawRoundedRect(QRectF(4.5, 11.5, 12, 8), 1.5, 1.5); line(p, 10, 11.5, 10, 6.5); QPainterPath a; a.moveTo(7.5, 8.5); a.lineTo(10, 5.5); a.lineTo(12.5, 8.5); p.drawPath(a);
        p.drawRect(QRectF(13.5, 4.5, 6, 6));
    } else if (n == "mask") {
        p.drawRect(QRectF(4.5, 4.5, 15, 15)); p.setBrush(c); p.drawEllipse(QPointF(12, 12), 4.5, 4.5);
    } else if (n == "eye") {
        QPainterPath e; e.moveTo(2.5, 12); e.cubicTo(6, 5.5, 18, 5.5, 21.5, 12); e.cubicTo(18, 18.5, 6, 18.5, 2.5, 12); p.drawPath(e);
        p.setBrush(c); p.drawEllipse(QPointF(12, 12), 3, 3);
    } else if (n == "eye_off") {
        QPainterPath e; e.moveTo(2.5, 12); e.cubicTo(6, 5.5, 18, 5.5, 21.5, 12); e.cubicTo(18, 18.5, 6, 18.5, 2.5, 12); p.setOpacity(0.45); p.drawPath(e); p.setOpacity(1);
        line(p, 4, 4, 20, 20);
    } else if (n == "lock") {
        p.drawRoundedRect(QRectF(5.5, 10.5, 13, 9.5), 1.8, 1.8);
        QPainterPath s; s.moveTo(8.5, 10.5); s.lineTo(8.5, 8); s.cubicTo(8.5, 3.5, 15.5, 3.5, 15.5, 8); s.lineTo(15.5, 10.5); p.drawPath(s);
    } else if (n == "alphalock") {
        p.drawRect(QRectF(4.5, 4.5, 15, 15));
        p.setBrush(c); p.drawRect(QRectF(4.5, 4.5, 7.5, 7.5)); p.drawRect(QRectF(12, 12, 7.5, 7.5));
    } else if (n == "trash") {
        line(p, 4.5, 7, 19.5, 7); line(p, 9.5, 7, 9.5, 4.5); line(p, 9.5, 4.5, 14.5, 4.5); line(p, 14.5, 4.5, 14.5, 7);
        QPainterPath t; t.moveTo(6.5, 7); t.lineTo(7.5, 20); t.lineTo(16.5, 20); t.lineTo(17.5, 7); p.drawPath(t); line(p, 10.5, 10, 10.5, 17); line(p, 13.5, 10, 13.5, 17);
    } else if (n == "duplicate") {
        p.drawRect(QRectF(8.5, 8.5, 11, 11)); QPainterPath b; b.moveTo(15.5, 8.5); b.lineTo(15.5, 4.5); b.lineTo(4.5, 4.5); b.lineTo(4.5, 15.5); b.lineTo(8.5, 15.5); p.drawPath(b);
    } else if (n == "merge") {
        line(p, 12, 3.5, 12, 14); QPainterPath a; a.moveTo(7.5, 10); a.lineTo(12, 14.5); a.lineTo(16.5, 10); p.drawPath(a); line(p, 5, 19.5, 19, 19.5);
    } else if (n == "mirror") {
        pen.setStyle(Qt::DashLine); p.setPen(pen); line(p, 12, 3.5, 12, 20.5); p.setPen(QPen(c, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath l; l.moveTo(9.5, 7.5); l.lineTo(3.5, 17.5); l.lineTo(9.5, 17.5); l.closeSubpath(); p.drawPath(l);
        QPainterPath r; r.moveTo(14.5, 7.5); r.lineTo(20.5, 17.5); r.lineTo(14.5, 17.5); r.closeSubpath(); p.setBrush(QColor(c.red(), c.green(), c.blue(), 90)); p.drawPath(r);
    } else if (n == "fit") {
        for (int sx : {-1, 1}) for (int sy : {-1, 1}) {
            const double cx = 12 + sx * 7.5, cy = 12 + sy * 6;
            QPainterPath a; a.moveTo(cx - sx * 4, cy); a.lineTo(cx, cy); a.lineTo(cx, cy - sy * 4); p.drawPath(a);
        }
    } else if (n == "tablet") {
        p.drawRoundedRect(QRectF(2.5, 6, 19, 12), 2, 2); p.drawRect(QRectF(5, 8.5, 9.5, 7)); p.setBrush(c); p.drawEllipse(QPointF(18, 12), 1.5, 1.5);
    } else if (n == "settings") {
        p.drawEllipse(QPointF(12, 12), 3.2, 3.2);
        for (int i = 0; i < 8; ++i) { const double a = i * M_PI / 4; line(p, 12 + std::cos(a) * 6.2, 12 + std::sin(a) * 6.2, 12 + std::cos(a) * 8.6, 12 + std::sin(a) * 8.6); }
    } else if (n == "reference") {
        p.drawRoundedRect(QRectF(3.5, 5.5, 17, 13), 1.5, 1.5);
        QPainterPath m; m.moveTo(5, 17); m.lineTo(10, 11); m.lineTo(13.5, 15); m.lineTo(16, 12.5); m.lineTo(19, 17); p.drawPath(m); p.setBrush(c); p.drawEllipse(QPointF(16.5, 9), 1.4, 1.4);
    } else if (n == "radial") {
        p.drawEllipse(QPointF(12, 12), 8.5, 8.5); p.drawEllipse(QPointF(12, 12), 2.5, 2.5);
        for (int i = 0; i < 4; ++i) { const double a = i * M_PI / 2 + M_PI / 4; line(p, 12 + std::cos(a) * 3, 12 + std::sin(a) * 3, 12 + std::cos(a) * 8.5, 12 + std::sin(a) * 8.5); }
    } else if (n == "swap") {
        QPainterPath a; a.moveTo(5, 9); a.lineTo(18, 9); p.drawPath(a); QPainterPath h; h.moveTo(15, 6); h.lineTo(18.5, 9); h.lineTo(15, 12); p.drawPath(h);
        line(p, 19, 15, 6, 15); QPainterPath h2; h2.moveTo(9, 12); h2.lineTo(5.5, 15); h2.lineTo(9, 18); p.drawPath(h2);
    } else if (n == "star") {
        QPolygonF s;
        for (int i = 0; i < 10; ++i) { const double r = (i % 2) ? 4.4 : 9.2, a = -M_PI / 2 + i * M_PI / 5; s << QPointF(12 + std::cos(a) * r, 12 + std::sin(a) * r); }
        p.drawPolygon(s);
    } else if (n == "plus") {
        line(p, 12, 5, 12, 19); line(p, 5, 12, 19, 12);
    } else if (n == "chevron") {
        QPainterPath a; a.moveTo(8, 9); a.lineTo(12, 14); a.lineTo(16, 9); p.drawPath(a);
    } else if (n == "rotate") {
        QPainterPath a; a.arcMoveTo(QRectF(5, 5, 14, 14), 40); a.arcTo(QRectF(5, 5, 14, 14), 40, 270); p.drawPath(a);
        QPainterPath h; h.moveTo(14.5, 3.5); h.lineTo(17.5, 6.8); h.lineTo(13, 8.2); p.drawPath(h);
    } else if (n == "play") {
        QPainterPath t; t.moveTo(8, 5.5); t.lineTo(19, 12); t.lineTo(8, 18.5); t.closeSubpath(); p.setBrush(c); p.drawPath(t);
    } else if (n == "pause") {
        p.setBrush(c); p.drawRoundedRect(QRectF(6.5, 5.5, 3.8, 13), 1, 1); p.drawRoundedRect(QRectF(13.7, 5.5, 3.8, 13), 1, 1);
    } else if (n == "step_prev") {
        QPainterPath t; t.moveTo(17, 6); t.lineTo(8, 12); t.lineTo(17, 18); t.closeSubpath(); p.setBrush(c); p.drawPath(t);
    } else if (n == "step_next") {
        QPainterPath t; t.moveTo(7, 6); t.lineTo(16, 12); t.lineTo(7, 18); t.closeSubpath(); p.setBrush(c); p.drawPath(t);
    } else if (n == "first") {
        line(p, 6, 6, 6, 18);
        QPainterPath t; t.moveTo(18, 6); t.lineTo(9.5, 12); t.lineTo(18, 18); t.closeSubpath(); p.setBrush(c); p.drawPath(t);
    } else if (n == "last") {
        line(p, 18, 6, 18, 18);
        QPainterPath t; t.moveTo(6, 6); t.lineTo(14.5, 12); t.lineTo(6, 18); t.closeSubpath(); p.setBrush(c); p.drawPath(t);
    } else if (n == "film") {
        p.drawRoundedRect(QRectF(4.5, 4.5, 15, 15), 2, 2);
        line(p, 9.5, 4.5, 9.5, 19.5); line(p, 14.5, 4.5, 14.5, 19.5); line(p, 4.5, 9.5, 19.5, 9.5); line(p, 4.5, 14.5, 19.5, 14.5);
    } else if (n == "onion") {
        p.drawEllipse(QRectF(4, 6, 11, 11));
        p.setBrush(QColor(c.red(), c.green(), c.blue(), 70)); p.drawEllipse(QRectF(9, 7, 11, 11));
    } else if (n == "guide") {
        pen.setStyle(Qt::DashLine); p.setPen(pen); line(p, 3, 18, 21, 6); p.setPen(QPen(c, 1.7)); p.setBrush(c); p.drawEllipse(QPointF(3.5, 17.6), 1.5, 1.5); p.drawEllipse(QPointF(20.5, 6.4), 1.5, 1.5);
    } else {
        p.drawRect(QRectF(5, 5, 14, 14));
    }
}
} // namespace

QPixmap drawIcon(const QString& name, int size, const QColor& colour, qreal dpr) {
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(size / 24.0, size / 24.0);
    paintGlyph(p, name, colour);
    return pm;
}
QIcon makeIcon(const QString& name, const QColor& colour, const QColor& active) {
    QIcon ic;
    for (int s : {16, 20, 24, 32, 40, 48}) {
        ic.addPixmap(drawIcon(name, s, colour, 2.0), QIcon::Normal, QIcon::Off);
        ic.addPixmap(drawIcon(name, s, active, 2.0), QIcon::Normal, QIcon::On);
        ic.addPixmap(drawIcon(name, s, active, 2.0), QIcon::Active, QIcon::Off);
        QColor dim = colour; dim.setAlphaF(0.35);
        ic.addPixmap(drawIcon(name, s, dim, 2.0), QIcon::Disabled, QIcon::Off);
    }
    return ic;
}

// The app icon: an original nib. A mint nib on a charcoal rounded square.
QPixmap appIconPixmap(int size) {
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(size / 64.0, size / 64.0);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#1f2124"));
    p.drawRoundedRect(QRectF(2, 2, 60, 60), 14, 14);
    // nib body
    QPainterPath nib;
    nib.moveTo(32, 9);
    nib.cubicTo(40, 20, 47, 29, 46, 38);
    nib.cubicTo(45.5, 44, 38, 51, 32, 55);
    nib.cubicTo(26, 51, 18.5, 44, 18, 38);
    nib.cubicTo(17, 29, 24, 20, 32, 9);
    nib.closeSubpath();
    p.setBrush(QColor("#5ee0b4"));
    p.drawPath(nib);
    // slit and breather hole
    p.setBrush(QColor("#1f2124"));
    p.drawEllipse(QPointF(32, 31), 3.4, 3.4);
    p.setPen(QPen(QColor("#1f2124"), 2.4, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(32, 34), QPointF(32, 54));
    // shoulder highlight
    p.setPen(QPen(QColor(255, 255, 255, 90), 1.8, Qt::SolidLine, Qt::RoundCap));
    QPainterPath hl; hl.moveTo(26.5, 24); hl.cubicTo(23.5, 29, 22.5, 33, 23, 37);
    p.drawPath(hl);
    return pm;
}
QIcon appIcon() {
    QIcon ic;
    for (int s : {16, 24, 32, 48, 64, 128, 256}) ic.addPixmap(appIconPixmap(s));
    return ic;
}
bool writeIco(const QString& path) {
    const int sizes[] = {16, 24, 32, 48, 64, 128, 256};
    QList<QByteArray> pngs;
    for (int s : sizes) {
        QByteArray ba; QBuffer b(&ba); b.open(QIODevice::WriteOnly);
        appIconPixmap(s).save(&b, "PNG");
        pngs << ba;
    }
    QByteArray out;
    auto w16 = [&](quint16 v) { out.append(char(v & 255)); out.append(char(v >> 8)); };
    auto w32 = [&](quint32 v) { for (int i = 0; i < 4; ++i) out.append(char((v >> (8 * i)) & 255)); };
    w16(0); w16(1); w16(quint16(pngs.size()));
    quint32 offset = 6 + 16 * pngs.size();
    for (int i = 0; i < pngs.size(); ++i) {
        const int s = sizes[i];
        out.append(char(s >= 256 ? 0 : s)); out.append(char(s >= 256 ? 0 : s)); out.append(char(0)); out.append(char(0));
        w16(1); w16(32); w32(quint32(pngs[i].size())); w32(offset);
        offset += quint32(pngs[i].size());
    }
    for (auto& p : pngs) out.append(p);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(out);
    return true;
}
} // namespace wp
