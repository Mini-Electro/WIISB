// Animation: timeline operations, undo across frames, the version-2 file format, GIF encoding.
#include "harness.h"
#include "helpers.h"
#include "core/AnimExport.h"
#include "core/ProjectIO.h"
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <numeric>

using namespace wp;

namespace {
struct Anim {
    Document doc{300, 200, 72};
    History hist{&doc};
    int ink = 0;
    Anim() {
        const int paper = doc.addPaintLayer("Paper", -1, 0xFFFFFFFFu);
        doc.find(paper)->carry = true;
        ink = doc.addPaintLayer("Ink");
        doc.setActive(ink);
        doc.enableAnimation(12);
    }
    // paints a solid 40x40 square of the given colour into the active layer of the current frame
    void dab(int x, u32 c) {
        Layer* l = doc.active();
        for (int y = 20; y < 60; ++y) for (int i = x; i < x + 40; ++i) l->pixels.setPixel(i, y, c);
    }
};
u32 red() { return pack(255, 255, 0, 0); }
u32 green() { return pack(255, 0, 255, 0); }
u32 blue() { return pack(255, 0, 0, 255); }
u32 at(const Document& d, int frame, int x, int y) { return reinterpret_cast<const u32*>(d.compositeFrame(frame).constScanLine(y))[x]; }
}

TEST(anim_a_still_becomes_frame_one_and_new_frames_keep_the_layer_setup) {
    Anim a;
    CHECK(a.doc.animated());
    CHECK_EQ(a.doc.frameCount(), 1);
    a.dab(10, red());
    const int f = a.doc.addFrame(false);
    CHECK_EQ(f, 1);
    CHECK_EQ(a.doc.frameCount(), 2);
    CHECK_EQ(a.doc.currentFrame(), 1);
    // same layers, ids and names; ink is empty, the "carry" paper is still white
    CHECK_EQ(int(a.doc.root().size()), 2);
    CHECK(a.doc.root()[1].name == "Ink" && a.doc.root()[1].id == a.ink);
    CHECK(a.doc.root()[1].pixels.isBlank());
    CHECK_EQ(at(a.doc, 1, 20, 30), 0xFFFFFFFFu);
    CHECK_EQ(a.doc.activeId(), a.ink);
    // frame 0 still has its drawing
    CHECK_EQ(at(a.doc, 0, 20, 30), red());
    a.doc.gotoFrame(0);
    CHECK_EQ(at(a.doc, 1, 20, 30), 0xFFFFFFFFu);   // composite of a parked frame
    CHECK(!a.doc.root()[1].pixels.isBlank());
}
TEST(anim_duplicate_shares_pixels_and_then_diverges) {
    Anim a;
    a.dab(10, red());
    a.doc.addFrame(true);
    CHECK_EQ(at(a.doc, 1, 20, 30), red());
    a.dab(100, blue());
    CHECK_EQ(at(a.doc, 1, 120, 30), blue());
    CHECK_EQ(at(a.doc, 0, 120, 30), 0xFFFFFFFFu);   // frame 0 was not touched
}
TEST(anim_frames_can_be_moved_and_removed_and_the_current_frame_follows_its_picture) {
    Anim a;
    a.dab(10, red());                 // frame 0: red
    a.doc.addFrame(false); a.dab(10, green());   // frame 1: green
    a.doc.addFrame(false); a.dab(10, blue());    // frame 2: blue, current
    CHECK_EQ(a.doc.currentFrame(), 2);
    CHECK(a.doc.moveFrame(2, 0));                // blue goes first
    CHECK_EQ(a.doc.currentFrame(), 0);
    CHECK_EQ(at(a.doc, 0, 20, 30), blue());
    CHECK_EQ(at(a.doc, 1, 20, 30), red());
    CHECK_EQ(at(a.doc, 2, 20, 30), green());
    CHECK(a.doc.moveFrame(1, 2));                // red after green; current (blue) unaffected
    CHECK_EQ(a.doc.currentFrame(), 0);
    CHECK_EQ(at(a.doc, 1, 20, 30), green());
    CHECK_EQ(at(a.doc, 2, 20, 30), red());
    a.doc.gotoFrame(1);
    CHECK(a.doc.removeFrame(1));                 // remove the one being edited
    CHECK_EQ(a.doc.frameCount(), 2);
    CHECK_EQ(at(a.doc, 0, 20, 30), blue());
    CHECK_EQ(at(a.doc, 1, 20, 30), red());
    CHECK(a.doc.removeFrame(0));
    CHECK(!a.doc.removeFrame(0));                // never the last frame
    CHECK_EQ(a.doc.frameCount(), 1);
    CHECK_EQ(at(a.doc, 0, 20, 30), red());
    CHECK(!a.doc.gotoFrame(5));
}
TEST(anim_fps_is_clamped_and_duration_follows) {
    Anim a;
    a.doc.setFps(0);   CHECK_EQ(a.doc.fps(), 1);
    a.doc.setFps(500); CHECK_EQ(a.doc.fps(), 120);
    a.doc.setFps(24);
    for (int i = 0; i < 23; ++i) a.doc.addFrame(true);
    CHECK_EQ(a.doc.frameCount(), 24);
    CHECK_NEAR(a.doc.durationSeconds(), 1.0, 1e-9);
}
TEST(anim_undo_and_redo_cover_frame_operations_and_survive_switching_frames) {
    Anim a;
    auto edit = [&](const QString& name, auto fn) { a.hist.begin(); fn(); a.hist.commit(name); };
    edit("Draw", [&] { a.dab(10, red()); });
    edit("New frame", [&] { a.doc.addFrame(false); });
    edit("Draw", [&] { a.dab(10, green()); });
    a.doc.gotoFrame(0);                         // not an edit
    CHECK_EQ(a.hist.count(), 3);
    std::vector<uint64_t> dirty; bool all = false;
    // undo the green drawing: the document goes back to frame 1 (where it happened) with an empty ink layer
    CHECK(a.hist.undo(&dirty, &all));
    CHECK(all);
    CHECK_EQ(a.doc.currentFrame(), 1);
    CHECK(a.doc.root()[1].pixels.isBlank());
    CHECK(a.hist.undo(&dirty, &all));           // undo "New frame"
    CHECK_EQ(a.doc.frameCount(), 1);
    CHECK_EQ(a.doc.currentFrame(), 0);
    CHECK_EQ(at(a.doc, 0, 20, 30), red());
    CHECK(a.hist.redo(&dirty, &all));
    CHECK_EQ(a.doc.frameCount(), 2);
    CHECK(a.hist.redo(&dirty, &all));
    CHECK_EQ(at(a.doc, 1, 20, 30), green());
    CHECK_EQ(at(a.doc, 0, 20, 30), red());
    // deleting a frame is one undo step, and undoing it brings the frame back intact
    edit("Delete frame", [&] { a.doc.removeFrame(0); });
    CHECK_EQ(a.doc.frameCount(), 1);
    CHECK(a.hist.undo(&dirty, &all));
    CHECK_EQ(a.doc.frameCount(), 2);
    CHECK_EQ(at(a.doc, 0, 20, 30), red());
    CHECK_EQ(at(a.doc, 1, 20, 30), green());
    // an edit that changes nothing records nothing
    const int n = a.hist.count();
    a.hist.begin(); a.hist.commit("Nothing");
    CHECK_EQ(a.hist.count(), n);
}

TEST(anim_project_file_round_trip_keeps_every_frame_and_the_settings) {
    Anim a;
    a.doc.setFps(18); a.doc.setLoopPlayback(false); a.doc.setOnionSkin(true);
    a.dab(10, red());
    a.doc.addFrame(false); a.dab(60, green());
    a.doc.addFrame(false); a.dab(110, blue());
    a.doc.gotoFrame(1);
    const QByteArray bytes = serializeProject(a.doc);
    CHECK_EQ(int(quint8(bytes[8])), 2);            // animated projects are format 2
    QString err;
    auto b = parseProject(bytes, &err);
    CHECK_MSG(b != nullptr, "%s", qPrintable(err));
    if (!b) return;
    CHECK(b->animated());
    CHECK_EQ(b->frameCount(), 3);
    CHECK_EQ(b->currentFrame(), 1);
    CHECK_EQ(b->fps(), 18);
    CHECK(!b->loopPlayback() && b->onionSkin());
    for (int f = 0; f < 3; ++f) CHECK(b->compositeFrame(f) == a.doc.compositeFrame(f));
    CHECK(b->nextId() > a.ink);
    b->gotoFrame(2);
    CHECK_EQ(at(*b, 2, 120, 30), blue());
    CHECK(b->root()[0].carry);                      // the carry flag is saved
    // a new frame made from the loaded copy keeps the paper
    b->addFrame(false);
    CHECK_EQ(at(*b, 3, 5, 5), 0xFFFFFFFFu);
}
TEST(anim_stills_are_still_format_1_and_animation_can_be_turned_off) {
    Anim a;
    a.dab(10, red());
    a.doc.addFrame(false); a.dab(10, green());
    a.doc.gotoFrame(0);
    a.doc.disableAnimation();
    CHECK(!a.doc.animated());
    CHECK_EQ(a.doc.frameCount(), 1);
    CHECK_EQ(int(quint8(serializeProject(a.doc)[8])), 1);
    CHECK_EQ(at(a.doc, 0, 20, 30), red());
}
TEST(anim_file_loader_rejects_damaged_animation_data) {
    Anim a;
    a.dab(10, red());
    a.doc.addFrame(false); a.dab(10, green());
    const QByteArray good = serializeProject(a.doc);
    QString err;
    CHECK(parseProject(good, &err) != nullptr);
    // flip a byte inside every position in the second half of the file: never a crash, always either ok or a message
    int rejected = 0;
    for (qsizetype i = good.size() / 2; i < good.size(); i += 97) {
        QByteArray bad = good;
        bad[i] = char(bad[i] ^ 0x5A);
        QString e;
        if (!parseProject(bad, &e)) { ++rejected; CHECK(!e.isEmpty()); }
    }
    CHECK(rejected > 0);
    // truncation
    for (qsizetype cut : {qsizetype(20), good.size() / 3, good.size() - 5}) {
        QString e;
        CHECK(parseProject(good.left(cut), &e) == nullptr);
        CHECK(!e.isEmpty());
    }
    // a format-2 header whose animation chunk was removed is refused, not opened as a still
    QByteArray noAnim = good;
    qsizetype pos = 16;
    qsizetype a0 = -1, a1 = -1;
    while (pos + 16 <= noAnim.size()) {
        quint64 len = 0;
        for (int k = 0; k < 8; ++k) len |= quint64(quint8(noAnim[pos + 8 + k])) << (8 * k);
        const qsizetype end = pos + 16 + qsizetype(len) + 4;
        if (!memcmp(noAnim.constData() + pos, "ANIM", 4)) { a0 = pos; a1 = end; }
        pos = end;
    }
    CHECK(a0 > 0);
    if (a0 > 0) {
        noAnim.remove(a0, a1 - a0);
        QString e;
        CHECK(parseProject(noAnim, &e) == nullptr);
    }
}

TEST(gif_delays_keep_the_exact_average_rate_and_never_go_below_two) {
    for (int fps : {1, 5, 8, 12, 15, 24, 25, 30, 50}) {
        const auto d = gifDelays(fps * 10, fps);                  // ten seconds of frames
        CHECK_EQ(std::accumulate(d.begin(), d.end(), 0), 1000);   // exactly 10.00 s
        for (int v : d) CHECK(v >= 2);
    }
    const auto d24 = gifDelays(24, 24);
    CHECK(*std::min_element(d24.begin(), d24.end()) == 4 && *std::max_element(d24.begin(), d24.end()) == 5);
    for (int v : gifDelays(10, 120)) CHECK_EQ(v, 2);              // faster than a GIF can play: clamped, not zero
}

namespace {
QImage solid(int w, int h, QColor c) { QImage i(w, h, QImage::Format_ARGB32_Premultiplied); i.fill(c); return i; }
std::vector<QImage> decodeGif(const QByteArray& bytes, std::vector<int>* delays = nullptr) {
    QBuffer buf;
    buf.setData(bytes);
    buf.open(QIODevice::ReadOnly);
    QImageReader r(&buf, "gif");
    std::vector<QImage> out;
    while (r.canRead()) {
        const QImage f = r.read();
        if (f.isNull()) break;
        if (delays) delays->push_back(r.nextImageDelay());
        out.push_back(f.convertToFormat(QImage::Format_ARGB32));
    }
    return out;
}
}

TEST(gif_encodes_a_file_that_qt_decodes_with_the_right_frames_delays_and_colours) {
    std::vector<QImage> frames = {solid(64, 48, QColor(255, 0, 0)), solid(64, 48, QColor(0, 200, 0)), solid(64, 48, QColor(0, 0, 255))};
    GifOptions o; o.fps = 10; o.loop = true; o.matte = Qt::white;
    QString err;
    const QByteArray gif = encodeGif(frames, o, &err);
    CHECK_MSG(!gif.isEmpty(), "%s", qPrintable(err));
    CHECK(gif.startsWith("GIF89a"));
    CHECK(gif.endsWith(char(0x3B)));
    std::vector<int> delays;
    const auto back = decodeGif(gif, &delays);
    CHECK_EQ(int(back.size()), 3);
    if (back.size() == 3) {
        CHECK_EQ(int(delays[0]), 100);   // Qt reports milliseconds: 10 fps = 100 ms
        for (int i = 0; i < 3; ++i) {
            const QColor want = QColor(frames[size_t(i)].pixel(5, 5));
            const QColor got = QColor(back[size_t(i)].pixel(5, 5));
            CHECK_MSG(std::abs(want.red() - got.red()) < 10 && std::abs(want.green() - got.green()) < 10 && std::abs(want.blue() - got.blue()) < 10,
                      "frame %d colour %s vs %s", i, qPrintable(want.name()), qPrintable(got.name()));
        }
    }
}
TEST(gif_lzw_survives_many_colours_and_long_runs_exactly) {
    // 200 distinct 5-bit colours in a noisy image large enough to force several LZW table resets and code-size growth
    QImage img(300, 260, QImage::Format_ARGB32);
    uint32_t seed = 12345;
    auto rnd = [&] { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const int k = int(rnd() % 200);
            img.setPixel(x, y, qRgb((k * 8) & 0xF8, ((k * 40) >> 1) & 0xF8, ((k * 24) & 0xF8)));
        }
    for (int y = 100; y < 160; ++y) for (int x = 0; x < img.width(); ++x) img.setPixel(x, y, qRgb(8, 16, 24));   // a long run
    GifOptions o; o.fps = 12; o.matte = Qt::black;
    const QByteArray gif = encodeGif({img.convertToFormat(QImage::Format_ARGB32_Premultiplied)}, o);
    const auto back = decodeGif(gif);
    CHECK_EQ(int(back.size()), 1);
    if (back.size() == 1) {
        int bad = 0;
        for (int y = 0; y < img.height(); ++y) for (int x = 0; x < img.width(); ++x) if (back[0].pixel(x, y) != img.pixel(x, y)) ++bad;
        CHECK_EQ(bad, 0);
    }
}
TEST(gif_keeps_transparency_when_no_matte_is_given) {
    QImage a(40, 40, QImage::Format_ARGB32_Premultiplied);
    a.fill(Qt::transparent);
    for (int y = 10; y < 30; ++y) for (int x = 10; x < 30; ++x) a.setPixel(x, y, qPremultiply(qRgba(200, 30, 30, 255)));
    GifOptions o; o.fps = 8;
    const QByteArray gif = encodeGif({a, a}, o);
    const auto back = decodeGif(gif);
    CHECK_EQ(int(back.size()), 2);
    if (back.size() == 2) {
        CHECK_EQ(qAlpha(back[0].pixel(2, 2)), 0);
        CHECK_EQ(qAlpha(back[0].pixel(20, 20)), 255);
        CHECK(std::abs(qRed(back[0].pixel(20, 20)) - 200) < 10);
    }
}
TEST(gif_and_png_sequence_exports_of_a_document) {
    Anim a;
    a.dab(10, red());
    a.doc.addFrame(false); a.dab(60, green());
    a.doc.addFrame(false); a.dab(110, blue());
    const QString dir = QDir::tempPath() + "/wiisb_anim_test_" + QString::number(QCoreApplication::applicationPid());
    QDir(dir).removeRecursively();
    GifOptions o; o.matte = Qt::white; o.fps = 99;     // the document's fps wins
    CHECK(exportGif(a.doc, dir + "/anim.gif", o).ok == false);   // folder doesn't exist yet: reported, not a crash
    QDir().mkpath(dir);
    CHECK(exportGif(a.doc, dir + "/anim.gif", o).ok);
    QFile f(dir + "/anim.gif");
    CHECK(f.open(QIODevice::ReadOnly));
    std::vector<int> delays;
    const auto back = decodeGif(f.readAll(), &delays);
    CHECK_EQ(int(back.size()), 3);
    if (!delays.empty()) CHECK(delays[0] >= 80 && delays[0] <= 90);   // 12 fps = about 83 ms
    QStringList files;
    CHECK(exportPngSequence(a.doc, dir + "/png", "cat", &files).ok);
    CHECK_EQ(int(files.size()), 3);
    CHECK(QFileInfo(dir + "/png/cat_0001.png").exists() && QFileInfo(dir + "/png/cat_0003.png").exists());
    QImage third(dir + "/png/cat_0003.png");
    CHECK_EQ(third.size().width(), 300);
    CHECK(QColor(third.pixel(120, 30)) == QColor(0, 0, 255));
    QDir(dir).removeRecursively();
}
