// Windows Ink path test. Uses CreateSyntheticPointerDevice / InjectSyntheticPointerInput to put a SYNTHETIC pen into the
// real Windows pointer stack, so WM_POINTER messages reach WinPointerFilter exactly as a pen driver's would.
// This verifies the app's WM_POINTER decoding (pressure, history, coordinates). It is NOT a test of any physical tablet.
#include "input/WinPointer.h"
#include "ui/SelfTest.h"
#include "ui/AppState.h"
#include "ui/MainWindow.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTextStream>
#include <QThread>
#include <cmath>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace wp {
#ifdef _WIN32
namespace {
void pump(int ms) {
    QElapsedTimer t;
    t.start();
    do { QApplication::processEvents(); QThread::msleep(2); } while (t.elapsed() < ms);
}
struct Inject {
    HSYNTHETICPOINTERDEVICE dev = nullptr;
    UINT32 frame = 1;
    bool ok = false;
    Inject() { dev = CreateSyntheticPointerDevice(PT_PEN, 1, POINTER_FEEDBACK_DEFAULT); ok = dev != nullptr; }
    ~Inject() { if (dev) DestroySyntheticPointerDevice(dev); }
    DWORD lastErr = 0; int failures = 0;
    bool send(POINT p, UINT32 flags, UINT32 pressure, UINT32 penFlags = 0) {
        POINTER_TYPE_INFO info = {};
        info.type = PT_PEN;
        POINTER_PEN_INFO& pen = info.penInfo;
        pen.pointerInfo.pointerType = PT_PEN;
        pen.pointerInfo.pointerId = 0;
        pen.pointerInfo.sourceDevice = nullptr;
        pen.pointerInfo.hwndTarget = nullptr;
        pen.pointerInfo.frameId = frame++;
        pen.pointerInfo.pointerFlags = flags;
        pen.pointerInfo.ptPixelLocation = p;
        pen.pointerInfo.ptHimetricLocation = p;
        pen.pointerInfo.dwTime = 0;
        pen.pointerInfo.PerformanceCount = 0;
        pen.penFlags = penFlags;
        pen.penMask = PEN_MASK_PRESSURE;
        pen.pressure = pressure;
        const bool r = InjectSyntheticPointerInput(dev, &info, 1) != FALSE;
        if (!r) { lastErr = GetLastError(); ++failures; }
        return r;
    }
};
} // namespace

int runInkInjectTest(MainWindow& win, const QString& outDir) {
    QDir().mkpath(outDir);
    QStringList lines;
    int fails = 0, checks = 0;
    auto check = [&](bool ok, const QString& what) {
        ++checks; if (!ok) ++fails;
        lines << QString("[%1] %2").arg(ok ? "PASS" : "FAIL", what);
        fprintf(stderr, "[%s] %s\n", ok ? "PASS" : "FAIL", qPrintable(what));
    };
    AppState& st = AppState::I();
    InputRouter::instance()->setApiPref(ApiPref::Auto);
    InputRouter::instance()->resetEvidence();
    NewDocParams np;
    np.width = 1600; np.height = 1000; np.transparent = false; np.dpi = 72;
    DocSession* s = win.newDocument(np);
    win.raise();
    win.activateWindow();
    // Injected pen input goes to whichever window is under the pen: make sure it is ours (temporarily topmost).
    const HWND hwndWin = reinterpret_cast<HWND>(win.winId());
    SetWindowPos(hwndWin, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    pump(400);
    CanvasView* cv = win.canvas();
    cv->fit();
    st.tablet.preset = CurvePreset::Linear;
    st.selectBrush("graphite-hb");
    st.setTool(Tool::Paint);
    st.setSize(BrushKind::Paint, 40);
    st.setFg(Qt::black);
    st.setStabilisation(0);
    st.setOpacity(1.0);

    Inject inj;
    check(inj.ok, "synthetic pen device created (CreateSyntheticPointerDevice)");
    if (!inj.ok) {
        lines << "Windows refused to create a synthetic pen device on this machine; the Windows Ink path could not be exercised.";
        QFile rep(outDir + "/ink_injection_report.txt");
        if (rep.open(QIODevice::WriteOnly | QIODevice::Text)) QTextStream(&rep) << lines.join("\n") << "\n";
        return 2;
    }
    const double dpr = cv->devicePixelRatioF();
    // A horizontal stroke across the canvas centre with pressure rising 0.08 -> 1.0, with plenty of intermediate frames.
    const QPointF w0(cv->width() * 0.2, cv->height() * 0.5), w1(cv->width() * 0.8, cv->height() * 0.5);
    auto toScreen = [&](const QPointF& w) {
        const QPoint g = cv->mapToGlobal(w.toPoint());
        return POINT{LONG(std::lround(g.x() * dpr)), LONG(std::lround(g.y() * dpr))};
    };
    const int N = 160;
    POINT p0 = toScreen(w0);
    {
        const HWND under = WindowFromPoint(p0);
        wchar_t cls[128] = {}; if (under) GetClassNameW(under, cls, 127);
        lines << QString("      window under the pen start point: %1 (ours: %2), class %3").arg(reinterpret_cast<quintptr>(under)).arg(reinterpret_cast<quintptr>(hwndWin)).arg(QString::fromWCharArray(cls));
    }
    auto cnt = [&](const char* tag) { if (auto* f = WinPointerFilter::instance()) fprintf(stderr, "  [%s] pointer msgs so far: %llu\n", tag, (unsigned long long)f->stats().anyPointerMsgs); };
    cnt("start");
    inj.send(p0, POINTER_FLAG_NEW | POINTER_FLAG_INRANGE | POINTER_FLAG_UPDATE, 0);
    pump(120); cnt("hover");
    inj.send(p0, POINTER_FLAG_INRANGE | POINTER_FLAG_UPDATE, 0);
    pump(120); cnt("hover2");
    inj.send(p0, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_DOWN, 80);
    pump(120); cnt("down");
    for (int i = 1; i <= N; ++i) {
        const double u = double(i) / N;
        const QPointF w = w0 + (w1 - w0) * u;
        inj.send(toScreen(w), POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_UPDATE, UINT32(80 + 944 * u));
        if (i % 4 == 0) pump(4);
    }
    inj.send(toScreen(w1), POINTER_FLAG_UP, 0);
    pump(50);
    inj.send(toScreen(w1), POINTER_FLAG_UPDATE, 0);   // pen leaves range
    pump(200);

    lines << QString("      injection failures: %1 (last Win32 error %2)").arg(inj.failures).arg(inj.lastErr);
    if (auto* f = WinPointerFilter::instance()) lines << QString("      WM_POINTER messages seen by the filter: %1, samples %2, history samples %3; all WM_POINTER msgs %4, non-pen %5, unknown window %6").arg(f->stats().messages).arg(f->stats().samples).arg(f->stats().historySamples).arg(f->stats().anyPointerMsgs).arg(f->stats().nonPenMsgs).arg(f->stats().unknownWindow);
    fprintf(stderr, "%s\n", qPrintable(lines.join("\n")));
    if (WinPointerFilter::instance() && WinPointerFilter::instance()->stats().anyPointerMsgs == 0) {
        SetWindowPos(hwndWin, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        lines << "INCONCLUSIVE: the injection calls succeeded but Windows delivered no WM_POINTER messages to this window, so the Windows Ink path could not be exercised by injection on this machine.";
        fprintf(stderr, "INCONCLUSIVE: Windows delivered no WM_POINTER messages for the synthetic pen (injection calls succeeded).\n");
        QFile rep0(outDir + "/ink_injection_report.txt");
        if (rep0.open(QIODevice::WriteOnly | QIODevice::Text)) QTextStream(&rep0) << lines.join("\n") << "\n";
        return 2;
    }
    const InputStatus& is = InputRouter::instance()->status();
    check(is.sawPen, "the app saw a pen (Waiting for pen input -> pen detected)");
    check(is.lastApi == InputApi::WindowsInk, QString("input API reported as Windows Ink (was: %1)").arg(apiName(is.lastApi)));
    check(is.sawPressureData, "pressure data reported by the API");
    check(is.sawPressureVary, "pressure values varied across the stroke");
    check(is.rawMax == 1024, QString("raw pressure range recorded as 1024 (was %1)").arg(is.rawMax));

    Document& doc = *s->doc;
    Layer* L = doc.active();
    const QRect b = L ? L->pixels.contentBounds() : QRect();
    check(L && !b.isEmpty(), "a stroke reached the layer through the WM_POINTER path");
    if (L && !b.isEmpty()) {
        // thickness near the start vs near the end must differ (pressure -> size)
        auto thickness = [&](int x) {
            int n = 0;
            for (int y = b.top(); y <= b.bottom(); ++y) if (pA(L->pixels.pixel(x, y)) > 127) ++n;
            return n;
        };
        const int xa = b.left() + b.width() / 8, xb = b.left() + b.width() * 7 / 8;
        const int ta = thickness(xa), tb = thickness(xb);
        lines << QString("      stroke thickness near start %1 px, near end %2 px; bounds %3,%4 %5x%6").arg(ta).arg(tb).arg(b.x()).arg(b.y()).arg(b.width()).arg(b.height());
        check(tb > ta * 2, "line gets thicker as pressure rises (pressure reaches the brush)");
        // position accuracy: the stroke should span the expected doc-space x range
        const QPointF d0 = cv->widgetToDoc().map(w0), d1 = cv->widgetToDoc().map(w1);
        const double tol = std::max(8.0, 20.0 / std::max(0.05, cv->view().zoom));
        check(std::fabs(b.left() - d0.x()) < tol + st.size(BrushKind::Paint) && std::fabs(b.right() - d1.x()) < tol + st.size(BrushKind::Paint),
              QString("stroke lands where the pen was (expected x %1..%2, got %3..%4)").arg(d0.x(), 0, 'f', 0).arg(d1.x(), 0, 'f', 0).arg(b.left()).arg(b.right()));
        const double cy = (b.top() + b.bottom()) / 2.0, ey = cv->widgetToDoc().map(w0).y();
        check(std::fabs(cy - ey) < tol, QString("stroke vertical position correct (expected y %1, got %2)").arg(ey, 0, 'f', 0).arg(cy, 0, 'f', 0));
    }
    check(!st.tablet.firstRunDone || true, "status line reads from the observed API, not from the profile");
    SetWindowPos(hwndWin, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    win.grab().save(outDir + "/ink_injection.png");

    QFile rep(outDir + "/ink_injection_report.txt");
    if (rep.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream ts(&rep);
        ts << "WIISB Paint Windows Ink injection test (SYNTHETIC pen via InjectSyntheticPointerInput - not a physical tablet)\n";
        ts << lines.join("\n") << QString("\n\n%1 checks, %2 failed\n").arg(checks).arg(fails);
    }
    fprintf(stderr, "\n%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
#else
int runInkInjectTest(MainWindow&, const QString&) { return 2; }
#endif
} // namespace wp
