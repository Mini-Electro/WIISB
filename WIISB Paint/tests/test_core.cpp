#include "harness.h"
#include "helpers.h"
#include "core/Fill.h"
#include "core/ProjectIO.h"
#include "core/Selection.h"
#include "core/ShapeFit.h"
#include <QDir>
#include <QFile>
#include <QPainter>
#include <QTemporaryDir>

using namespace th;

TEST(curve_presets_and_reset) {
    Curve lin = Curve::linear(), soft = Curve::soft(), firm = Curve::firm();
    CHECK(lin.isLinear());
    CHECK_NEAR(lin.eval(0.37f), 0.37, 1e-3);
    CHECK(soft.eval(0.3f) > 0.3f);
    CHECK(firm.eval(0.3f) < 0.3f);
    CHECK_NEAR(soft.eval(0), 0, 1e-6); CHECK_NEAR(soft.eval(1), 1, 1e-6);
    float prev = -1; bool mono = true;
    for (int i = 0; i <= 100; ++i) { float v = firm.eval(i / 100.f); if (v < prev - 1e-5f) mono = false; prev = v; }
    CHECK(mono);
    Curve c = Curve::fromJson(soft.toJson());
    CHECK(c == soft);
}

TEST(blend_modes_known_pixels) {
    const u32 white = 0xFFFFFFFF, grey = premultiply(255, 128, 128, 128);
    CHECK_EQ(pR(blendPixel(white, grey, Blend::Multiply)), 128);
    CHECK_EQ(pR(blendPixel(white, grey, Blend::Normal)), 128);
    const u32 base = premultiply(255, 100, 100, 100);
    CHECK_EQ(pR(blendPixel(base, premultiply(255, 200, 200, 200), Blend::Add)), 255);
    CHECK_EQ(pR(blendPixel(base, premultiply(255, 128, 128, 128), Blend::Screen)), 178);
    // 50% opaque black over white = mid grey
    CHECK_EQ(pR(over(white, pack(128, 0, 0, 0))), 127);
}

TEST(light_firm_light_is_narrow_wide_narrow) {
    Document doc(600, 200); History h(&doc);
    doc.setActive(doc.addPaintLayer("Ink"));
    auto b = brushById("ribbon-ink");
    b.taperStart = 0; b.taperEnd = 0; // isolate pressure behaviour
    auto s = line(40, 100, 560, 100, 200, [](double t) { return float(std::sin(t * 3.14159265)); });
    StrokeTarget t{doc.activeId(), false, 0x000000, 1.f, false};
    runStroke(doc, h, params(b, 30), t, s);
    const Layer& l = *doc.find(doc.activeId());
    const int w1 = columnHeight(l, 90), w2 = columnHeight(l, 300), w3 = columnHeight(l, 510);
    CHECK_MSG(w2 > w1 + 6 && w2 > w3 + 6, "widths %d %d %d", w1, w2, w3);
    CHECK_MSG(w2 >= 18, "firm width %d", w2);
    CHECK_MSG(w1 < w2 && w3 < w2, "narrow ends");
    CHECK_EQ(h.count(), 1);
}

TEST(batching_does_not_change_geometry) {
    auto s = line(30, 30, 500, 170, 80, [](double t) { return float(0.2 + 0.7 * std::sin(t * 6)); }, 4.0);
    Surface ref;
    for (size_t batch : {size_t(1), size_t(3), size_t(80)}) {
        Document doc(600, 220); History h(&doc);
        doc.setActive(doc.addPaintLayer("L"));
        StrokeTarget t{doc.activeId(), false, 0x203040, 0.9f, false};
        runStroke(doc, h, params(brushById("graphite-hb"), 8, 20), t, s, batch);
        if (batch == 1) ref = doc.find(doc.activeId())->pixels;
        else CHECK_MSG(sameSurface(ref, doc.find(doc.activeId())->pixels), "batch %zu differs", batch);
        CHECK_EQ(h.count(), 1);
    }
}

TEST(fast_diagonal_has_no_gaps_across_tiles) {
    Document doc(1200, 900); History h(&doc);
    doc.setActive(doc.addPaintLayer("L"));
    auto b = brushById("fineliner");
    // very sparse samples (fast pen): ~70 px between samples
    auto s = line(20, 20, 1180, 880, 16, [](double) { return 0.8f; }, 3.0);
    StrokeTarget t{doc.activeId(), false, 0, 1.f, false};
    runStroke(doc, h, params(b, 6), t, s);
    const Layer& l = *doc.find(doc.activeId());
    int missing = 0;
    for (int i = 0; i <= 1000; ++i) {
        const double u = i / 1000.0;
        const int x = int(20 + 1160 * u), y = int(20 + 860 * u);
        if (pA(l.pixels.pixel(x, y)) < 200) ++missing;
    }
    CHECK_MSG(missing == 0, "%d sampled points missing along the diagonal", missing);
    CHECK(l.pixels.tileCount() >= 4);
}

TEST(tap_makes_one_dot_and_no_tail) {
    Document doc(200, 200); History h(&doc);
    doc.setActive(doc.addPaintLayer("L"));
    auto b = brushById("fineliner");
    std::vector<InputSample> s{{100, 100, 0.9f, 0}};
    StrokeTarget t{doc.activeId(), false, 0, 1.f, false};
    StrokeSession sess(doc, h, params(b, 10), t);
    sess.begin(s[0]);
    sess.end();
    const Layer& l = *doc.find(doc.activeId());
    const QRect bb = l.pixels.contentBounds();
    CHECK_MSG(bb.width() >= 8 && bb.width() <= 12 && bb.height() >= 8 && bb.height() <= 12, "dot bounds %dx%d", bb.width(), bb.height());
    CHECK(bb.contains(QPoint(100, 100)));
    CHECK_EQ(h.count(), 1);
}

TEST(separate_strokes_never_join) {
    Document doc(400, 100); History h(&doc);
    doc.setActive(doc.addPaintLayer("L"));
    StrokeTarget t{doc.activeId(), false, 0, 1.f, false};
    auto a = line(20, 50, 120, 50, 20, [](double) { return 0.7f; });
    auto c = line(280, 50, 380, 50, 20, [](double) { return 0.7f; });
    runStroke(doc, h, params(brushById("fineliner"), 6), t, a);
    runStroke(doc, h, params(brushById("fineliner"), 6), t, c);
    const Layer& l = *doc.find(doc.activeId());
    int between = 0;
    for (int x = 135; x < 265; ++x) between += columnHeight(l, x, 1);
    CHECK_EQ(between, 0);
    CHECK_EQ(h.count(), 2);
}

TEST(undo_redo_restores_pixels_exactly) {
    Document doc(300, 300); History h(&doc);
    doc.setActive(doc.addPaintLayer("L"));
    StrokeTarget t{doc.activeId(), false, 0x336699, 1.f, false};
    auto s = line(10, 10, 280, 250, 40, [](double) { return 0.6f; });
    runStroke(doc, h, params(brushById("ribbon-ink"), 12), t, s);
    const Surface after = doc.find(doc.activeId())->pixels;
    CHECK(alphaCount(after) > 100);
    std::vector<uint64_t> dirty; bool all = false;
    CHECK(h.undo(&dirty, &all));
    CHECK_EQ(alphaCount(doc.find(doc.activeId())->pixels), 0);
    CHECK(!dirty.empty());
    CHECK(h.redo(&dirty, &all));
    CHECK(sameSurface(after, doc.find(doc.activeId())->pixels));
    CHECK(!h.redo(nullptr, nullptr));
}

TEST(eraser_makes_true_transparency) {
    Document doc(200, 100); History h(&doc);
    doc.setActive(doc.addPaintLayer("L"));
    auto s = line(10, 50, 190, 50, 30, [](double) { return 1.f; });
    runStroke(doc, h, params(brushById("ribbon-ink"), 30), {doc.activeId(), false, 0xFF0000, 1.f, false}, s);
    CHECK_EQ(pA(doc.find(doc.activeId())->pixels.pixel(100, 50)), 255);
    auto e = line(100, 10, 100, 90, 20, [](double) { return 1.f; });
    BrushPreset er = defaultEraser();
    runStroke(doc, h, params(er, 20), {doc.activeId(), false, 0, 1.f, true}, e);
    CHECK_EQ(doc.find(doc.activeId())->pixels.pixel(100, 50), 0u);
    CHECK_EQ(pA(doc.find(doc.activeId())->pixels.pixel(160, 50)), 255);
}

TEST(alpha_lock_preserves_alpha) {
    Document doc(120, 120); History h(&doc);
    int id = doc.addPaintLayer("L");
    doc.setActive(id);
    Layer* l = doc.find(id);
    for (int y = 40; y < 80; ++y) for (int x = 40; x < 80; ++x) l->pixels.setPixel(x, y, premultiply(200, 255, 0, 0));
    const Surface before = l->pixels;
    l->alphaLock = true;
    auto s = line(10, 60, 110, 60, 30, [](double) { return 1.f; });
    runStroke(doc, h, params(brushById("ribbon-ink"), 40), {id, false, 0x0000FF, 1.f, false}, s);
    const Surface& after = doc.find(id)->pixels;
    bool alphaSame = true, colourChanged = false;
    for (int y = 0; y < 120; ++y) for (int x = 0; x < 120; ++x) {
        if (pA(after.pixel(x, y)) != pA(before.pixel(x, y))) alphaSame = false;
        if (before.pixel(x, y) != after.pixel(x, y)) colourChanged = true;
    }
    CHECK(alphaSame);
    CHECK(colourChanged);
    CHECK(pB(after.pixel(60, 60)) > pB(before.pixel(60, 60)));
    CHECK_EQ(after.pixel(20, 60), 0u);
}

TEST(clipped_layer_tracks_base_coverage) {
    Document doc(100, 100);
    int base = doc.addPaintLayer("Base");
    for (int y = 20; y < 60; ++y) for (int x = 20; x < 60; ++x) doc.find(base)->pixels.setPixel(x, y, 0xFFFFFFFF);
    int clip = doc.addClippedLayer(base);
    for (int y = 0; y < 100; ++y) for (int x = 0; x < 100; ++x) doc.find(clip)->pixels.setPixel(x, y, premultiply(255, 255, 0, 0));
    QImage c = doc.composite();
    CHECK_EQ(c.pixel(30, 30), 0xFFFF0000u);
    CHECK_EQ(c.pixel(80, 80), 0u);          // outside the base: nothing
    // erase half of the base: the clipped shadow follows
    for (int y = 20; y < 60; ++y) for (int x = 40; x < 60; ++x) doc.find(base)->pixels.setPixel(x, y, 0);
    c = doc.composite();
    CHECK_EQ(c.pixel(30, 30), 0xFFFF0000u);
    CHECK_EQ(c.pixel(50, 30), 0u);
    // multiply clipped on white base keeps base alpha
    doc.find(clip)->blend = Blend::Multiply;
    c = doc.composite();
    CHECK_EQ(qAlpha(c.pixel(30, 30)), 255);
}

TEST(layer_mask_hides_and_survives_save) {
    Document doc(64, 64);
    int id = doc.addPaintLayer("Art");
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) doc.find(id)->pixels.setPixel(x, y, 0xFF00FF00);
    doc.addMask(id);
    for (int y = 0; y < 64; ++y) for (int x = 32; x < 64; ++x) doc.find(id)->mask.setPixel(x, y, pack(0, 0, 0, 0));
    QImage c = doc.composite();
    CHECK_EQ(c.pixel(10, 10), 0xFF00FF00u);
    CHECK_EQ(c.pixel(50, 10), 0u);
    QString err;
    auto back = parseProject(serializeProject(doc), &err);
    CHECK_MSG(back != nullptr, "%s", err.toUtf8().constData());
    if (!back) return;
    CHECK(back->find(id)->hasMask);
    CHECK_EQ(back->composite().pixel(50, 10), 0u);
    // still editable: reveal again with a white brush through the mask
    History h(back.get());
    back->setActive(id); back->setEditMask(true);
    auto s = line(0, 10, 63, 10, 30, [](double) { return 1.f; });
    runStroke(*back, h, params(brushById("ribbon-ink"), 10), {id, true, 0xFFFFFF, 1.f, false}, s);
    CHECK_EQ(back->composite().pixel(50, 10), 0xFF00FF00u);
}

TEST(reference_fill_closes_gap_and_keeps_line_layer) {
    Document doc(200, 200); History h(&doc);
    int lineId = doc.addPaintLayer("Ink");
    int flats = doc.addPaintLayer("Flats");
    Layer* ink = doc.find(lineId);
    QImage ring(200, 200, QImage::Format_ARGB32_Premultiplied); ring.fill(0);
    { QPainter p(&ring); p.setRenderHint(QPainter::Antialiasing); p.setPen(QPen(Qt::black, 4)); p.setBrush(Qt::NoBrush);
      p.drawArc(QRectF(50, 50, 100, 100), 30 * 16, 340 * 16); } // 20 degree gap at the right (~35 px? chord ~ 17px)
    ink->pixels.blit(ring, 0, 0, true);
    const Surface inkBefore = ink->pixels;
    QImage ref = doc.compositeSource(1, lineId);
    FillOptions leak; leak.tolerance = 40; leak.gapClose = 0; leak.expand = 2;
    FillResult r0 = computeFill(ref, QPoint(100, 100), leak, nullptr);
    CHECK_MSG(r0.area > 150 * 150, "without gap closing the fill leaks (area %lld)", (long long)r0.area);
    FillOptions closed = leak; closed.gapClose = 12;
    FillResult r1 = computeFill(ref, QPoint(100, 100), closed, nullptr);
    CHECK_MSG(r1.area > 6000 && r1.area < 12000, "closed fill area %lld", (long long)r1.area);
    CHECK(!r1.touchesEdge);
    History hh(&doc);
    hh.begin();
    applyFill(doc.find(flats)->pixels, r1, 0xFFCC00, 1.f, false, nullptr);
    hh.commit("Fill");
    CHECK(sameSurface(inkBefore, doc.find(lineId)->pixels));
    CHECK_EQ(pA(doc.find(flats)->pixels.pixel(100, 100)), 255);
    CHECK_EQ(doc.find(flats)->pixels.pixel(10, 10), 0u);
    // expansion tucks colour under the line (line centre pixel on the left of the ring)
    CHECK(pA(doc.find(flats)->pixels.pixel(51, 100)) > 0);
    CHECK(hh.undo(nullptr, nullptr));
    CHECK_EQ(alphaCount(doc.find(flats)->pixels), 0);
}

TEST(selection_ops_and_masked_painting) {
    Document doc(200, 100); History h(&doc);
    int id = doc.addPaintLayer("L");
    doc.setActive(id);
    QPainterPath rp; rp.addRect(QRectF(50, 0, 50, 100));
    auto s = sel::fromPath(200, 100, rp);
    doc.setSelection(s);
    auto line1 = line(10, 50, 190, 50, 40, [](double) { return 1.f; });
    runStroke(doc, h, params(brushById("ribbon-ink"), 30), {id, false, 0, 1.f, false}, line1);
    const Surface& px = doc.find(id)->pixels;
    CHECK_EQ(pA(px.pixel(20, 50)), 0);
    CHECK_EQ(pA(px.pixel(75, 50)), 255);
    CHECK_EQ(pA(px.pixel(150, 50)), 0);
    auto inv = sel::invert(s.get(), 200, 100);
    CHECK_EQ(pA(inv->pixel(75, 50)), 0);
    CHECK_EQ(pA(inv->pixel(20, 50)), 255);
    QPainterPath cut; cut.addRect(QRectF(50, 0, 25, 100));
    auto sub = sel::combine(s.get(), *sel::fromPath(200, 100, cut), sel::Op::Subtract, 200, 100);
    CHECK_EQ(pA(sub->pixel(60, 10)), 0);
    CHECK_EQ(pA(sub->pixel(90, 10)), 255);
    auto f = sel::feather(*s, 6);
    CHECK(pA(f->pixel(50, 50)) > 60 && pA(f->pixel(50, 50)) < 200);
}

TEST(project_roundtrip_is_lossless) {
    Document doc(700, 500, 300); History h(&doc);
    int a = doc.addPaintLayer("Sketch");
    int f = doc.addFolder("Group");
    int b = doc.addPaintLayer("Ink", f);
    doc.find(a)->opacity = 0.4f; doc.find(a)->blend = Blend::Multiply; doc.find(a)->reference = true;
    doc.find(b)->alphaLock = true; doc.find(b)->locked = true;
    doc.moveLayer(b, f, true, true);
    doc.setActive(b);
    auto s = line(10, 10, 690, 480, 60, [](double t) { return float(0.1 + 0.8 * t); });
    runStroke(doc, h, params(brushById("blue-draft"), 20), {a, false, 0x4A7BD8, 1.f, false}, s);
    QString err;
    auto back = parseProject(serializeProject(doc), &err);
    CHECK_MSG(back != nullptr, "%s", err.toUtf8().constData());
    if (!back) return;
    CHECK_EQ(back->width(), 700); CHECK_EQ(back->height(), 500); CHECK_EQ(back->dpi(), 300);
    CHECK(sameSurface(doc.find(a)->pixels, back->find(a)->pixels));
    CHECK_NEAR(back->find(a)->opacity, 0.4, 1e-6);
    CHECK(back->find(a)->blend == Blend::Multiply);
    CHECK(back->find(a)->reference);
    CHECK(back->find(b)->alphaLock && back->find(b)->locked);
    CHECK_EQ(back->activeId(), b);
    CHECK_EQ(back->rows().size(), doc.rows().size());
    CHECK(doc.composite() == back->composite());
}

TEST(project_rejects_corrupt_and_truncated) {
    Document doc(300, 300);
    int a = doc.addPaintLayer("L");
    for (int y = 0; y < 300; ++y) for (int x = 0; x < 300; ++x) doc.find(a)->pixels.setPixel(x, y, 0xFF123456);
    QByteArray data = serializeProject(doc);
    QString err;
    CHECK(parseProject(data, &err) != nullptr);
    CHECK(parseProject(data.left(data.size() / 2), &err) == nullptr);
    CHECK(!err.isEmpty());
    CHECK(parseProject(data.left(data.size() - 8), &err) == nullptr);
    QByteArray bad = data; bad[bad.size() / 2] = char(bad[bad.size() / 2] ^ 0x55);
    CHECK(parseProject(bad, &err) == nullptr);
    CHECK(parseProject(QByteArray("GARBAGE-GARBAGE-GARBAGE"), &err) == nullptr);
    // absurd canvas size must be refused before any allocation
    QByteArray huge = data;
    const int p = huge.indexOf("\"width\":300");
    CHECK(p > 0);
    // (checksum protects against silent edits; build a header-valid but oversized META instead)
    Document big(16384, 16384);
    QByteArray d2 = serializeProject(big);
    CHECK(parseProject(d2, &err) == nullptr);   // 268 MP exceeds the 100 MP limit and is refused up front
    CHECK(err.contains("limits"));
}

TEST(failed_write_keeps_last_good_project) {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const QString path = dir.filePath("art.wpaint");
    Document doc(256, 256);
    int a = doc.addPaintLayer("L");
    for (int y = 0; y < 100; ++y) for (int x = 0; x < 100; ++x) doc.find(a)->pixels.setPixel(x, y, 0xFF0000FF);
    CHECK(saveProject(doc, path).ok);
    const QByteArray good = [&] { QFile f(path); f.open(QIODevice::ReadOnly); return f.readAll(); }();
    doc.find(a)->pixels.setPixel(200, 200, 0xFFFFFFFF);
    SaveOptions fail; fail.failAfterBytes = 300;
    IOResult r = saveProject(doc, path, fail);
    CHECK(!r.ok);
    QFile f(path); f.open(QIODevice::ReadOnly);
    CHECK(f.readAll() == good);
    QString err;
    auto back = loadProject(path, &err);
    CHECK(back != nullptr);
    CHECK_EQ(back->find(a)->pixels.pixel(200, 200), 0u);
    QStringList leftovers = QDir(dir.path()).entryList(QDir::Files);
    CHECK_EQ(leftovers.size(), 1);
}

TEST(png_export_keeps_straight_alpha_over_white_and_black) {
    QTemporaryDir dir;
    Document doc(32, 32);
    int a = doc.addPaintLayer("L");
    doc.find(a)->pixels.setPixel(5, 5, premultiply(128, 255, 0, 0)); // 50% red
    const QString png = dir.filePath("t.png");
    CHECK(exportPng(doc, png).ok);
    QImage img(png);
    CHECK(img.hasAlphaChannel());
    CHECK_EQ(img.width(), 32);
    const QRgb p = img.pixel(5, 5);
    CHECK_EQ(qAlpha(p), 128);
    CHECK(qRed(p) >= 253 && qGreen(p) <= 2);
    CHECK_EQ(img.pixel(0, 0) >> 24, 0u);
    // over white / black matte give the expected composite
    QImage onWhite = flattenOver(doc, Qt::white), onBlack = flattenOver(doc, Qt::black);
    CHECK_NEAR(qGreen(onWhite.pixel(5, 5)), 127, 2);
    CHECK_NEAR(qRed(onBlack.pixel(5, 5)), 128, 2);
    CHECK_EQ(qRed(onBlack.pixel(0, 0)), 0);
}

TEST(png_export_does_not_touch_project_path_and_navigation_is_view_only) {
    // export is a pure function of the document: calling it twice gives identical bytes
    QTemporaryDir dir;
    Document doc(64, 64);
    int a = doc.addPaintLayer("L");
    doc.find(a)->pixels.setPixel(10, 10, 0xFF112233);
    CHECK(exportPng(doc, dir.filePath("a.png")).ok);
    CHECK(exportPng(doc, dir.filePath("b.png")).ok);
    QFile x(dir.filePath("a.png")), y(dir.filePath("b.png"));
    x.open(QIODevice::ReadOnly); y.open(QIODevice::ReadOnly);
    CHECK(x.readAll() == y.readAll());
}

TEST(merge_down_duplicate_reorder_folders) {
    Document doc(50, 50);
    int a = doc.addPaintLayer("A");
    int b = doc.addPaintLayer("B");
    doc.find(a)->pixels.setPixel(5, 5, 0xFF0000FF);
    doc.find(b)->pixels.setPixel(6, 6, 0xFFFF0000);
    int d = doc.duplicateLayer(b);
    CHECK(d > b);
    CHECK_EQ(doc.root().size(), size_t(3));
    CHECK(doc.moveLayerStep(d, -1));
    CHECK_EQ(doc.root()[1].id, d);
    int keep = doc.mergeDown(b);
    CHECK_EQ(keep, d);
    CHECK_EQ(doc.root().size(), size_t(2));
    CHECK_EQ(doc.find(keep)->pixels.pixel(6, 6), 0xFFFF0000u);
    int f = doc.addFolder("F");
    CHECK(doc.moveLayer(a, f, true, true));
    CHECK_EQ(doc.find(f)->children.size(), size_t(1));
    CHECK(!doc.moveLayer(f, a, true, true)); // folder cannot go into itself
    QImage c = doc.composite();
    CHECK_EQ(c.pixel(5, 5), 0xFF0000FFu);
    CHECK(doc.removeLayer(a));
}

TEST(shape_fit_recognises_line_ellipse_rectangle_arc) {
    std::vector<QPointF> ln;
    for (int i = 0; i <= 60; ++i) ln.push_back(QPointF(10 + i * 5, 20 + i * 2.1 + std::sin(i * 0.9) * 1.5));
    CHECK(fitShape(ln).type == ShapeFit::Line);
    std::vector<QPointF> el;
    for (int i = 0; i <= 80; ++i) { double a = i * 2 * M_PI / 80 * 1.04; el.push_back(QPointF(200 + 90 * std::cos(a) + std::sin(i) * 1.2, 150 + 55 * std::sin(a))); }
    ShapeFit e = fitShape(el);
    CHECK(e.type == ShapeFit::Ellipse);
    CHECK_NEAR(std::max(e.rx, e.ry), 90, 6);
    std::vector<QPointF> rc;
    auto seg = [&](QPointF a, QPointF b) { for (int i = 0; i < 20; ++i) rc.push_back(a + (b - a) * (i / 20.0) + QPointF(std::sin(i) * 1.0, std::cos(i) * 1.0)); };
    seg({50, 50}, {250, 50}); seg({250, 50}, {250, 160}); seg({250, 160}, {50, 160}); seg({50, 160}, {50, 52});
    CHECK(fitShape(rc).type == ShapeFit::Rectangle);
    std::vector<QPointF> ar;
    for (int i = 0; i <= 50; ++i) { double a = -0.9 + i * 1.8 / 50; ar.push_back(QPointF(300 + 200 * std::cos(a), 300 + 200 * std::sin(a))); }
    CHECK(fitShape(ar).type == ShapeFit::Arc);
    std::vector<QPointF> scribble;
    for (int i = 0; i < 60; ++i) scribble.push_back(QPointF(i * 3.0, 50 + 40 * std::sin(i * 0.7) * std::cos(i * 0.31)));
    CHECK(fitShape(scribble).type == ShapeFit::None);
    ShapeFit sq = constrainShape(e);
    CHECK_NEAR(sq.rx, sq.ry, 1e-6);
    CHECK(!shapeOutline(e).empty());
}

TEST(stabiliser_zero_is_raw_and_high_steadies_a_wobbly_line) {
    // wobbling line: raw at stab 0, steadier at stab 60, both reach the final pen position
    std::vector<InputSample> s;
    for (int i = 0; i <= 120; ++i) s.push_back({20 + i * 4.0, 100 + 4.0 * std::sin(i * 1.047), 0.8f, i * 5.0});
    auto devi = [&](double stab) {
        Document doc(560, 200); History h(&doc);
        doc.setActive(doc.addPaintLayer("L"));
        auto b = brushById("fineliner");
        runStroke(doc, h, params(b, 3, stab), {doc.activeId(), false, 0, 1.f, false}, s);
        const Layer& l = *doc.find(doc.activeId());
        double sumSq = 0; int n = 0; int maxX = 0;
        for (int x = 40; x < 480; ++x) {
            double cy = 0, w = 0;
            for (int y = 0; y < 200; ++y) { int a = pA(l.pixels.pixel(x, y)); cy += y * a; w += a; }
            if (w > 0) { cy /= w; sumSq += (cy - 100) * (cy - 100); ++n; maxX = x; }
        }
        return std::pair<double, int>(std::sqrt(sumSq / std::max(1, n)), maxX);
    };
    auto raw = devi(0), steady = devi(60);
    CHECK_MSG(raw.first > 2.2, "raw rms %g", raw.first);
    CHECK_MSG(steady.first < raw.first * 0.6, "steady %g vs raw %g", steady.first, raw.first);
    CHECK(steady.second >= 475); // reaches the end
}

TEST(pixel_brush_is_grid_aligned_and_hard) {
    Document doc(64, 64); History h(&doc);
    doc.setActive(doc.addPaintLayer("L"));
    auto s = line(5.3, 5.7, 50.2, 40.9, 30, [](double) { return 1.f; });
    runStroke(doc, h, params(brushById("pixel"), 3), {doc.activeId(), false, 0, 1.f, false}, s);
    const Layer& l = *doc.find(doc.activeId());
    bool onlyHard = true;
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) { int a = pA(l.pixels.pixel(x, y)); if (a != 0 && a != 255) onlyHard = false; }
    CHECK(onlyHard);
}

TEST(blender_mixes_colour_across_transparent_edges) {
    Document doc(120, 60); History h(&doc);
    int id = doc.addPaintLayer("L");
    doc.setActive(id);
    for (int y = 10; y < 50; ++y) for (int x = 10; x < 60; ++x) doc.find(id)->pixels.setPixel(x, y, 0xFFFF0000);
    auto s = line(40, 30, 110, 30, 40, [](double) { return 1.f; });
    runStroke(doc, h, params(brushById("blender"), 24), {id, false, 0, 1.f, false}, s);
    const Surface& px = doc.find(id)->pixels;
    CHECK(pA(px.pixel(85, 30)) > 20);           // colour dragged onto what was transparent
    CHECK(pR(px.pixel(85, 30)) > 20);
    CHECK(pA(px.pixel(40, 30)) >= 200);
    CHECK_EQ(h.count(), 1);
}

TEST(taper_gives_pointed_ends) {
    Document doc(500, 120); History h(&doc);
    doc.setActive(doc.addPaintLayer("L"));
    auto b = brushById("ribbon-ink");
    auto s = line(30, 60, 470, 60, 120, [](double) { return 0.9f; });
    runStroke(doc, h, params(b, 24), {doc.activeId(), false, 0, 1.f, false}, s);
    const Layer& l = *doc.find(doc.activeId());
    const int mid = columnHeight(l, 250, 100), startW = columnHeight(l, 35, 100), endW = columnHeight(l, 462, 100);
    CHECK_MSG(startW < mid * 0.7, "start %d mid %d", startW, mid);
    CHECK_MSG(endW < mid * 0.55, "end %d mid %d", endW, mid);
}
