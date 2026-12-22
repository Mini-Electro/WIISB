#include "WinPointer.h"
#include "InputRouter.h"
#include <QWidget>
#include <algorithm>
#include <vector>

#ifdef _WIN32
#include <windows.h>

namespace wp {
namespace {
double qpcToMs(UINT64 ticks, DWORD fallbackMs) {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    if (ticks == 0 || freq.QuadPart == 0) return double(fallbackMs);
    return double(ticks) * 1000.0 / double(freq.QuadPart);
}
// Screen position (physical px, sub-pixel when the device exposes it).
QPointF screenPos(const POINTER_PEN_INFO& pi) {
    const POINTER_INFO& p = pi.pointerInfo;
    QPointF px(p.ptPixelLocationRaw.x, p.ptPixelLocationRaw.y);
    if (p.ptPixelLocationRaw.x == 0 && p.ptPixelLocationRaw.y == 0) px = QPointF(p.ptPixelLocation.x, p.ptPixelLocation.y);
    RECT dev{}, disp{};
    if (p.sourceDevice && GetPointerDeviceRects(p.sourceDevice, &dev, &disp) && dev.right > dev.left && dev.bottom > dev.top) {
        const double sx = disp.left + double(p.ptHimetricLocationRaw.x - dev.left) * (disp.right - disp.left) / double(dev.right - dev.left);
        const double sy = disp.top + double(p.ptHimetricLocationRaw.y - dev.top) * (disp.bottom - disp.top) / double(dev.bottom - dev.top);
        // trust the high-resolution value only when it agrees with the integer pixel position (guards odd drivers)
        if (std::abs(sx - px.x()) < 3.0 && std::abs(sy - px.y()) < 3.0) return QPointF(sx, sy);
    }
    return px;
}
} // namespace

PointerEvent decodePenSample(const tagPOINTER_PEN_INFO& pi, unsigned msg, bool newest) {
    PointerEvent pe;
    pe.pen = true;
    pe.api = InputApi::WindowsInk;
    pe.pointerId = pi.pointerInfo.pointerId;
    pe.pressure = 0.f;
    if (pi.penMask & PEN_MASK_PRESSURE) {
        pe.hasPressure = true;
        pe.rawPressure = int(pi.pressure);
        pe.rawMax = 1024;
        pe.pressure = std::clamp(float(pi.pressure) / 1024.f, 0.f, 1.f);   // Windows Ink pressure is 0..1024
    }
    pe.eraserEnd = (pi.penFlags & (PEN_FLAG_INVERTED | PEN_FLAG_ERASER)) != 0;
    pe.barrel = (pi.penFlags & PEN_FLAG_BARREL) != 0;
    pe.tMs = qpcToMs(pi.pointerInfo.PerformanceCount, pi.pointerInfo.dwTime);
    const bool contact = (pi.pointerInfo.pointerFlags & POINTER_FLAG_INCONTACT) != 0;
    const bool isLeave = msg == WM_POINTERLEAVE, isDown = msg == WM_POINTERDOWN, isUp = msg == WM_POINTERUP;
    if (isLeave && newest) pe.phase = PointerEvent::Leave;
    else if (isDown && newest) pe.phase = PointerEvent::Down;
    else if (isUp && newest) pe.phase = PointerEvent::Up;
    else pe.phase = contact ? PointerEvent::Move : PointerEvent::Hover;
    if (isDown && !newest) pe.phase = PointerEvent::Move;   // earlier history of a down message
    pe.device = QStringLiteral("Windows pen");
    return pe;
}

bool WinPointerFilter::nativeEventFilter(const QByteArray& eventType, void* message, qintptr*) {
    if (!m_enabled || eventType != "windows_generic_MSG") return false;
    MSG* msg = static_cast<MSG*>(message);
    switch (msg->message) {
    case WM_POINTERDOWN: case WM_POINTERUPDATE: case WM_POINTERUP: case WM_POINTERENTER: case WM_POINTERLEAVE:
    case WM_POINTERCAPTURECHANGED:
        break;
    default: return false;
    }
    const UINT32 id = GET_POINTERID_WPARAM(msg->wParam);
    ++m_stats.anyPointerMsgs;
    POINTER_INPUT_TYPE type = PT_POINTER;
    if (!GetPointerType(id, &type) || type != PT_PEN) { ++m_stats.nonPenMsgs; return false; }   // only pens are ours
    QWidget* w = QWidget::find(reinterpret_cast<WId>(msg->hwnd));
    if (!w) { ++m_stats.unknownWindow; return false; }
    QWidget* top = w->window();
    InputRouter* r = m_router;
    ++m_stats.messages;

    if (msg->message == WM_POINTERCAPTURECHANGED) {
        r->cancelActive("capture lost");
        return false;
    }
    POINTER_PEN_INFO cur{};
    if (!GetPointerPenInfo(id, &cur)) return false;

    // coalesced history: newest first; the newest entry is the current sample (already included)
    std::vector<POINTER_PEN_INFO> hist;
    if (msg->message == WM_POINTERUPDATE) {
        UINT32 count = 0;
        if (GetPointerPenInfoHistory(id, &count, nullptr) && count > 1 && count < 512) {
            hist.resize(count);
            if (!GetPointerPenInfoHistory(id, &count, hist.data())) hist.clear();
            else hist.resize(count);
        }
    }
    if (hist.empty()) hist.push_back(cur);

    POINT origin{0, 0};
    ClientToScreen(msg->hwnd, &origin);
    const double dpr = top->devicePixelRatioF();
    const bool isUp = msg->message == WM_POINTERUP;
    const bool isDown = msg->message == WM_POINTERDOWN;
    const bool isLeave = msg->message == WM_POINTERLEAVE;

    bool consumed = false;
    for (int i = int(hist.size()) - 1; i >= 0; --i) {   // oldest first
        const POINTER_PEN_INFO& pi = hist[size_t(i)];
        const bool newest = i == 0;
        PointerEvent pe = decodePenSample(pi, msg->message, newest);
        if (!(pi.penMask & PEN_MASK_PRESSURE)) ++m_stats.noPressureSamples;
        const QPointF sp = screenPos(pi);
        const QPointF client((sp.x() - origin.x) / dpr, (sp.y() - origin.y) / dpr);
        ++m_stats.samples;
        if (!newest) ++m_stats.historySamples;
        if (r->handleNativePen(top, client, pe)) consumed = true;
    }
    return consumed;
}
} // namespace wp
#else
namespace wp { bool WinPointerFilter::nativeEventFilter(const QByteArray&, void*, qintptr*) { return false; } }
#endif
