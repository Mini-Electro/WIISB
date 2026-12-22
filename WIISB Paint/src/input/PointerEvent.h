// Normalised pointer events. Every input source (Windows Ink, Qt tablet events, mouse) is converted to this
// before it reaches the canvas, so the canvas has exactly one code path.
#pragma once
#include <QPointF>
#include <QString>
#include <Qt>

namespace wp {
enum class InputApi { None = 0, WindowsInk, QtTablet, Mouse };
inline const char* apiName(InputApi a) {
    switch (a) {
    case InputApi::WindowsInk: return "Windows Ink (WM_POINTER)";
    case InputApi::QtTablet: return "Qt tablet events";
    case InputApi::Mouse: return "Mouse";
    default: return "none";
    }
}
struct PointerEvent {
    enum Phase { Hover, Down, Move, Up, Leave, Cancel } phase = Hover;
    QPointF pos;                 // target-widget local, logical pixels
    float pressure = 0.f;        // 0..1 as received (profile curve not yet applied)
    bool hasPressure = false;    // true only when the API reported a pressure value
    bool pen = false;            // false for mouse
    bool eraserEnd = false;      // pen flipped / driver reports eraser
    bool barrel = false;         // a pen side button is held (as reported by the API)
    double tMs = 0;              // monotonic milliseconds (sub-ms where the API allows)
    InputApi api = InputApi::None;
    quint32 pointerId = 0;
    Qt::KeyboardModifiers mods;
    Qt::MouseButtons buttons;    // mouse path only
    int rawPressure = -1;        // the number the API actually delivered
    int rawMax = 0;              // the range of that number (1024 for Windows Ink; 0 = already normalised)
    QString device;
};
} // namespace wp
