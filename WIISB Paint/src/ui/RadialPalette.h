// Radial palette: 8 slots (brushes / tools) around a centre colour disc and a hue ring.
// Opened by right-click, the pen's upper button or Q. Tap-style (click a wedge) or hold-and-release.
#pragma once
#include "ui/AppState.h"
#include <QWidget>

namespace wp {
class RadialPalette : public QWidget {
    Q_OBJECT
public:
    explicit RadialPalette(QWidget* parent = nullptr);
    // Shows centred on `globalPos`, kept fully on the screen that contains it.
    void openAt(const QPoint& globalPos, bool holdStyle);
    // Release of a hold gesture: choose the wedge under the cursor (centre cancels).
    void releaseHold();
    bool isOpen() const { return isVisible(); }
    void dismiss();
    int slotAt(const QPoint& local, bool* centre = nullptr, bool* hueRing = nullptr) const;
signals:
    void closedWith(const QString& slot);   // empty = cancelled
protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void hideEvent(QHideEvent*) override;
private:
    void choose(int slot);
    QString labelFor(const QString& slot) const;
    QPointF centre() const { return QPointF(width() / 2.0, height() / 2.0); }
    int m_hover = -1;
    bool m_hoverCentre = false;
    bool m_hold = false;
    bool m_draggingHue = false;
    qint64 m_openedAt = 0;
};
} // namespace wp
