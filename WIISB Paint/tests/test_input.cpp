// Input-path tests. Everything here is SIMULATED (constructed structures / injected events); no physical tablet is involved.
#include "harness.h"
#include "helpers.h"
#include "input/InputRouter.h"
#include "input/Shortcuts.h"
#include "input/TabletConfig.h"
#include "input/WinPointer.h"
#include "ui/AppState.h"
#include "ui/CanvasView.h"
#include <QMouseEvent>
#include <QWidget>
#ifdef _WIN32
#include <windows.h>
#endif

using namespace wp;

namespace {
struct Rec { std::vector<PointerEvent> ev; };
PointerEvent pen(PointerEvent::Phase ph, float p = 0.5f, bool hasP = true, quint32 id = 7) {
    PointerEvent e;
    e.phase = ph; e.pen = true; e.api = InputApi::WindowsInk; e.pointerId = id;
    e.pressure = p; e.hasPressure = hasP; e.pos = QPointF(10, 10); e.tMs = nowMs();
    e.rawPressure = int(p * 1024); e.rawMax = hasP ? 1024 : 0;
    return e;
}
}

#ifdef _WIN32
static POINTER_PEN_INFO penInfo(UINT32 pressure, bool withMask = true, UINT32 flags = 0, UINT32 penFlags = 0) {
    POINTER_PEN_INFO p = {};
    p.pointerInfo.pointerType = PT_PEN;
    p.pointerInfo.pointerId = 3;
    p.pointerInfo.pointerFlags = flags;
    p.penFlags = penFlags;
    p.penMask = withMask ? PEN_MASK_PRESSURE : 0;
    p.pressure = pressure;
    return p;
}
TEST(winink_pressure_is_divided_by_1024) {
    const auto lo = decodePenSample(penInfo(0), WM_POINTERUPDATE, true);
    const auto mid = decodePenSample(penInfo(512), WM_POINTERUPDATE, true);
    const auto hi = decodePenSample(penInfo(1024), WM_POINTERUPDATE, true);
    CHECK(lo.hasPressure && hi.hasPressure);
    CHECK_NEAR(lo.pressure, 0.0, 1e-6);
    CHECK_NEAR(mid.pressure, 0.5, 1e-6);
    CHECK_NEAR(hi.pressure, 1.0, 1e-6);
    CHECK_EQ(hi.rawMax, 1024);
    CHECK_EQ(mid.rawPressure, 512);
    const auto over = decodePenSample(penInfo(5000), WM_POINTERUPDATE, true);
    CHECK_NEAR(over.pressure, 1.0, 1e-6);   // out-of-range values never exceed full pressure
    CHECK(mid.pen && mid.api == InputApi::WindowsInk);
}
TEST(winink_missing_pressure_is_reported_as_missing) {
    const auto e = decodePenSample(penInfo(900, false), WM_POINTERUPDATE, true);
    CHECK(!e.hasPressure);      // never invent pressure when the API did not deliver any
    CHECK_NEAR(e.pressure, 0.0, 1e-6);
}
TEST(winink_buttons_eraser_and_phases) {
    auto e = decodePenSample(penInfo(100, true, POINTER_FLAG_INCONTACT, PEN_FLAG_BARREL), WM_POINTERUPDATE, true);
    CHECK(e.barrel && !e.eraserEnd && e.phase == PointerEvent::Move);
    e = decodePenSample(penInfo(100, true, POINTER_FLAG_INRANGE, PEN_FLAG_INVERTED), WM_POINTERUPDATE, true);
    CHECK(e.eraserEnd && !e.barrel && e.phase == PointerEvent::Hover);
    e = decodePenSample(penInfo(100, true, POINTER_FLAG_INCONTACT, PEN_FLAG_ERASER), WM_POINTERUPDATE, true);
    CHECK(e.eraserEnd);
    CHECK(decodePenSample(penInfo(10), WM_POINTERDOWN, true).phase == PointerEvent::Down);
    CHECK(decodePenSample(penInfo(10), WM_POINTERUP, true).phase == PointerEvent::Up);
    CHECK(decodePenSample(penInfo(10), WM_POINTERLEAVE, true).phase == PointerEvent::Leave);
    // coalesced history that belongs to a down message is movement, not another down
    CHECK(decodePenSample(penInfo(10, true, POINTER_FLAG_INCONTACT), WM_POINTERDOWN, false).phase == PointerEvent::Move);
}
TEST(winink_timestamps_use_the_performance_counter) {
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    POINTER_PEN_INFO a = penInfo(10), b = penInfo(10);
    a.pointerInfo.PerformanceCount = UINT64(f.QuadPart);             // exactly one second
    b.pointerInfo.PerformanceCount = UINT64(f.QuadPart) + UINT64(f.QuadPart / 200);   // + 5 ms
    const auto ea = decodePenSample(a, WM_POINTERUPDATE, true), eb = decodePenSample(b, WM_POINTERUPDATE, true);
    CHECK_NEAR(eb.tMs - ea.tMs, 5.0, 0.01);
    CHECK_NEAR(ea.tMs, 1000.0, 0.01);
}
#endif

TEST(router_hover_never_draws) {
    QWidget w; w.resize(100, 100);
    InputRouter r;
    Rec rec;
    r.registerTarget(&w, [&](const PointerEvent& e) { rec.ev.push_back(e); });
    r.injectForTest(&w, pen(PointerEvent::Hover, 0.f));
    r.injectForTest(&w, pen(PointerEvent::Hover, 0.f));
    CHECK_EQ(int(rec.ev.size()), 2);
    for (auto& e : rec.ev) CHECK(e.phase == PointerEvent::Hover);
    // a Move/Up with no Down is never promoted into a stroke
    r.injectForTest(&w, pen(PointerEvent::Move, 0.5f));
    r.injectForTest(&w, pen(PointerEvent::Up, 0.f));
    CHECK_EQ(int(rec.ev.size()), 2);
    r.unregisterTarget(&w);
}
TEST(router_one_source_per_stroke) {
    QWidget w; w.resize(100, 100);
    InputRouter r;
    Rec rec;
    r.registerTarget(&w, [&](const PointerEvent& e) { rec.ev.push_back(e); });
    r.injectForTest(&w, pen(PointerEvent::Down, 0.4f));
    PointerEvent m = pen(PointerEvent::Move, 0.5f); m.api = InputApi::Mouse; m.pen = false; m.pointerId = 1;
    r.injectForTest(&w, m);            // a different source mid-stroke must be swallowed
    PointerEvent md = pen(PointerEvent::Down, 0.5f); md.api = InputApi::Mouse; md.pen = false; md.pointerId = 1;
    r.injectForTest(&w, md);
    r.injectForTest(&w, pen(PointerEvent::Move, 0.6f));
    r.injectForTest(&w, pen(PointerEvent::Up, 0.f));
    int downs = 0, ups = 0;
    for (auto& e : rec.ev) { downs += e.phase == PointerEvent::Down; ups += e.phase == PointerEvent::Up; CHECK(e.api == InputApi::WindowsInk); }
    CHECK_EQ(downs, 1);
    CHECK_EQ(ups, 1);
    CHECK(!r.strokeActive());
    // after the stroke the other source may start its own
    r.injectForTest(&w, md);
    CHECK(r.strokeActive());
    r.unregisterTarget(&w);
}
TEST(router_cancel_finishes_the_stroke_and_ignores_stragglers) {
    QWidget w; w.resize(100, 100);
    InputRouter r;
    Rec rec;
    r.registerTarget(&w, [&](const PointerEvent& e) { rec.ev.push_back(e); });
    r.injectForTest(&w, pen(PointerEvent::Down, 0.4f));
    r.injectForTest(&w, pen(PointerEvent::Move, 0.5f));
    r.cancelActive("test: focus lost");
    CHECK(!r.strokeActive());
    CHECK(rec.ev.back().phase == PointerEvent::Cancel);
    const size_t n = rec.ev.size();
    r.injectForTest(&w, pen(PointerEvent::Move, 0.5f));   // the pen is still down on the tablet but the stroke is over
    r.injectForTest(&w, pen(PointerEvent::Up, 0.f));
    CHECK_EQ(int(rec.ev.size()), int(n));
    r.injectForTest(&w, pen(PointerEvent::Down, 0.4f));  // a fresh contact starts normally
    CHECK(r.strokeActive());
    r.unregisterTarget(&w);
}
TEST(router_status_waits_for_evidence) {
    QWidget w; w.resize(100, 100);
    InputRouter r;
    r.registerTarget(&w, [](const PointerEvent&) {});
    CHECK(!r.status().sawPen);                 // "Waiting for pen input"
    CHECK(r.status().lastApi == InputApi::None);
    r.injectForTest(&w, pen(PointerEvent::Hover, 0.f));
    CHECK(r.status().sawPen);
    CHECK(r.status().lastApi == InputApi::WindowsInk);
    CHECK(!r.status().sawPressureVary);
    r.injectForTest(&w, pen(PointerEvent::Down, 0.2f));
    CHECK(!r.status().sawPressureVary);         // one reading proves nothing
    for (int i = 0; i < 4; ++i) r.injectForTest(&w, pen(PointerEvent::Move, 0.15f + 0.05f * i));
    for (int i = 0; i < 4; ++i) r.injectForTest(&w, pen(PointerEvent::Move, 0.7f + 0.05f * i));
    r.injectForTest(&w, pen(PointerEvent::Up, 0.f));
    CHECK(r.status().sawPressureData);
    CHECK(r.status().sawPressureVary);
    CHECK_EQ(r.status().rawMax, 1024);
    r.resetEvidence();
    CHECK(!r.status().sawPen);
    // a pen that reports no pressure at all is detected as such
    r.injectForTest(&w, pen(PointerEvent::Hover, 0.f, false));
    r.injectForTest(&w, pen(PointerEvent::Down, 0.f, false));
    r.injectForTest(&w, pen(PointerEvent::Up, 0.f, false));
    CHECK(r.status().sawPen && !r.status().sawPressureData);
    r.unregisterTarget(&w);
}
TEST(router_swallows_mouse_events_that_qt_synthesises_from_a_pen) {
    QWidget w; w.resize(100, 100);
    InputRouter r;
    Rec rec;
    r.registerTarget(&w, [&](const PointerEvent& e) { rec.ev.push_back(e); });
    QMouseEvent synth(QEvent::MouseButtonPress, QPointF(5, 5), QPointF(5, 5), QPointF(5, 5), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier, Qt::MouseEventSynthesizedBySystem);
    CHECK(r.handleMouse(&w, &synth));
    CHECK(rec.ev.empty());                    // swallowed, never drawn a second time
    QMouseEvent real(QEvent::MouseButtonPress, QPointF(5, 5), QPointF(5, 5), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    CHECK(r.handleMouse(&w, &real));
    CHECK_EQ(int(rec.ev.size()), 1);
    CHECK(rec.ev[0].api == InputApi::Mouse && !rec.ev[0].pen);
    QMouseEvent rel(QEvent::MouseButtonRelease, QPointF(5, 5), QPointF(5, 5), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    r.handleMouse(&w, &rel);
    r.unregisterTarget(&w);
}

TEST(shortcuts_have_one_owner_per_key) {
    auto& sm = ShortcutMap::I();
    sm.resetAll();
    const QString clash = sm.conflictFor(QKeySequence("Ctrl+Z"), "edit.redo");
    CHECK(!clash.isEmpty());                                           // Ctrl+Z belongs to Undo
    CHECK(sm.conflictFor(QKeySequence("Ctrl+Z"), "edit.undo").isEmpty());
    CHECK(sm.idForKey(QKeySequence("B")) == "tool.brush");
    CHECK(sm.idForKey(QKeySequence("Ctrl+Shift+Z")) == "edit.redo");
    // every default key maps to exactly one command
    QMap<QString, QString> seen;
    for (const CommandDef& d : sm.defs())
        for (const QString& k : d.defaults) {
            const QString norm = QKeySequence(k).toString(QKeySequence::PortableText);
            CHECK_MSG(!seen.contains(norm) || seen[norm] == d.id, "key %s used by %s and %s", qPrintable(norm), qPrintable(seen.value(norm)), qPrintable(d.id));
            seen[norm] = d.id;
        }
}
TEST(m10k_2018_suggested_layout_matches_the_spec) {
    const auto g = defaultKeyGuide();
    const char* sends[10] = {"Ctrl+Z", "Ctrl+Shift+Z", "B", "I", "Space", "M", "G", "L", "Ctrl+Shift+N", "Ctrl+S"};
    int found = 0;
    for (int i = 0; i < 10; ++i) {
        for (const auto& e : g) if (e.control == QString("Key %1").arg(i + 1)) { CHECK(e.driverSends == sends[i]); ++found; }
    }
    CHECK_EQ(found, 10);
    bool upper = false, lower = false, round = false;
    for (const auto& e : g) {
        if (e.control.startsWith("Upper")) { upper = e.driverSends.contains("Right click") && e.driverSends.contains("Q"); }
        if (e.control.startsWith("Lower")) { lower = e.driverSends == "E" && e.actionId == "tool.eraser"; }
        if (e.control.startsWith("Round")) { round = e.actionId.isEmpty(); }   // stays in the driver
    }
    CHECK(upper); CHECK(lower); CHECK(round);
}
TEST(m10k_2018_profile_is_distinct_and_has_no_tilt) {
    const auto& a = profileById("gaomon_m10k_2018");
    const auto& b = profileById("gaomon_m10k_pro");
    CHECK(a.id != b.id && a.name != b.name);
    CHECK(!a.tilt);
    CHECK_EQ(a.advertisedLevels, 8192);
    CHECK_EQ(a.expressKeys, 10);
    CHECK_EQ(a.penButtons, 2);
    CHECK(a.ring && a.roundKey && a.screenless);
    CHECK_NEAR(a.activeWidthIn, 10.0, 1e-9);
    CHECK_NEAR(a.activeHeightIn, 6.25, 1e-9);
    TabletConfig c;
    CHECK(c.preset == CurvePreset::Linear);       // starts linear
    CHECK_NEAR(c.effectiveCurve().eval(0.37f), 0.37, 1e-3);
    CHECK(c.effectiveCurve().eval(0.5f) > 0.4);
}
TEST(ring_wheel_partial_steps_accumulate) {
    WheelAccumulator a;
    CHECK_EQ(a.feed(30), 0);
    CHECK_EQ(a.feed(30), 0);
    CHECK_EQ(a.feed(30), 0);
    CHECK_EQ(a.feed(30), 1);        // 4 x 30 = one notch, nothing lost
    CHECK_EQ(a.feed(-120), -1);
    CHECK_EQ(a.feed(240), 2);
    CHECK_EQ(a.feed(15), 0);
    a.reset();
    CHECK_EQ(a.feed(100), 0);
}
TEST(ring_event_text_and_defaults) {
    RingEvent e; e.kind = RingEvent::Wheel; e.wheelSign = 1;
    CHECK(e.text().contains("up"));
    RingEvent k; k.kind = RingEvent::Key; k.key = "]";
    CHECK(k.text() == "]");
    CHECK(RingEvent().text().contains("not taught"));
    const auto modes = defaultRingModes();
    CHECK(modes.size() >= 3);
    for (auto& m : modes) CHECK(m.cw.kind == RingEvent::None);   // nothing is assumed until the user teaches it
}

TEST(view_transform_round_trips_for_every_zoom_rotation_and_mirror) {
    DocSession s;
    s.doc = std::make_unique<Document>(3000, 2000, 300);
    s.doc->setActive(s.doc->addPaintLayer("L"));
    s.hist = std::make_unique<History>(s.doc.get());
    CanvasView v;
    v.resize(1100, 700);
    v.setSession(&s);
    for (bool mirror : {false, true})
        for (double rot : {0.0, 17.0, 90.0, 213.0})
            for (double pct : {25.0, 100.0, 400.0}) {
                v.setMirror(mirror);
                v.resetRotation();
                v.rotateBy(rot);
                v.setZoomPercent(pct);
                const QTransform fwd = v.docToWidget(), inv = v.widgetToDoc();
                for (QPointF d : {QPointF(0, 0), QPointF(1500, 1000), QPointF(2999, 1999), QPointF(123.5, 987.25)}) {
                    const QPointF back = inv.map(fwd.map(d));
                    CHECK_NEAR(back.x(), d.x(), 1e-6);
                    CHECK_NEAR(back.y(), d.y(), 1e-6);
                }
                CHECK_NEAR(v.zoomPercent(), pct, 0.5);
                // the view centre always sits in the middle of the widget
                const QPointF c = fwd.map(v.view().centerDoc);
                CHECK_NEAR(c.x(), v.width() / 2.0, 1e-6);
                CHECK_NEAR(c.y(), v.height() / 2.0, 1e-6);
            }
    v.setSession(nullptr);
}
TEST(view_changes_never_touch_pixels) {
    DocSession s;
    s.doc = std::make_unique<Document>(400, 300, 72);
    s.doc->setActive(s.doc->addPaintLayer("L"));
    s.hist = std::make_unique<History>(s.doc.get());
    s.doc->find(s.doc->activeId())->pixels.setPixel(10, 10, pack(255, 255, 0, 0));
    const QImage before = s.doc->composite();
    CanvasView v;
    v.resize(800, 600);
    v.setSession(&s);
    v.toggleMirror(); v.rotateBy(33); v.setZoomPercent(250); v.panBy(QPointF(40, -25)); v.fit(); v.resetRotation(); v.toggleMirror();
    CHECK(s.doc->composite() == before);
    CHECK(!s.dirty);
    v.setSession(nullptr);
}
TEST(canvas_pointer_hover_is_not_a_stroke_and_undo_is_one_step_per_stroke) {
    DocSession s;
    s.doc = std::make_unique<Document>(500, 400, 72);
    s.doc->setActive(s.doc->addPaintLayer("L"));
    s.hist = std::make_unique<History>(s.doc.get());
    AppState& st = AppState::I();
    st.selectBrush("fineliner");
    st.setTool(Tool::Paint);
    CanvasView v;
    v.resize(900, 700);
    v.show();
    v.setSession(&s);
    auto mk = [&](PointerEvent::Phase ph, QPointF doc, float p) {
        PointerEvent e; e.phase = ph; e.pen = true; e.api = InputApi::WindowsInk; e.hasPressure = true; e.pressure = p;
        e.pos = v.docToWidget().map(doc); e.tMs = nowMs(); e.pointerId = 9;
        return e;
    };
    v.pointerForTest(mk(PointerEvent::Hover, {100, 100}, 0));
    CHECK(s.doc->find(s.doc->activeId())->pixels.isBlank());
    CHECK(!s.hist->canUndo());
    v.pointerForTest(mk(PointerEvent::Down, {100, 100}, 0.6f));
    for (int i = 1; i <= 30; ++i) v.pointerForTest(mk(PointerEvent::Move, {100.0 + i * 5, 100.0 + i}, 0.7f));
    v.pointerForTest(mk(PointerEvent::Up, {250, 130}, 0));
    CHECK(!s.doc->find(s.doc->activeId())->pixels.isBlank());
    CHECK_EQ(s.hist->count(), 1);
    CHECK(s.dirty);
    v.undo();
    CHECK(s.doc->find(s.doc->activeId())->pixels.isBlank());
    v.redo();
    CHECK(!s.doc->find(s.doc->activeId())->pixels.isBlank());
    v.setSession(nullptr);
}
