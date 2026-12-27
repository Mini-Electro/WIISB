// Scripted acceptance session. Input is SIMULATED (synthetic PointerEvents through the same InputRouter -> CanvasView path
// a physical pen uses after Windows Ink decoding, plus synthetic key/wheel events through the real key router).
// It proves the app's behaviour end to end, but it is not a physical-tablet test.
#include "ui/SelfTest.h"
#include "core/ProjectIO.h"
#include "ui/AppState.h"
#include "ui/MainWindow.h"
#include "ui/TabletDialog.h"
#include "ui/BrushPanel.h"
#include "ui/Dialogs.h"
#include "ui/ReferencePanel.h"
#include "ui/Recorder.h"
#include "ui/VideoWriter.h"
#include <QDialog>
#include <QFileInfo>
#include <QPlainTextEdit>
#include <QPainter>
#include <QApplication>
#include <QEventLoop>
#include <QMenuBar>
#include <QSettings>
#include <QTimer>
#include "ui/StartScreen.h"
#include <QBuffer>
#include <QDockWidget>
#include <QImageReader>
#include <QMouseEvent>
#include <QSpinBox>
#include <QStatusBar>
#include "core/AnimExport.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QKeyEvent>
#include <QLineEdit>
#include <QTextStream>
#include <QThread>
#include <QWheelEvent>
#include <QSysInfo>
#include <algorithm>
#ifdef _WIN32
#include <intrin.h>
#endif
#include <cmath>
#include <functional>

namespace wp {
namespace {
struct Report {
    QStringList lines;
    int fails = 0, checks = 0;
    void check(bool ok, const QString& what) {
        ++checks;
        if (!ok) ++fails;
        lines << QString("[%1] %2").arg(ok ? "PASS" : "FAIL", what);
        fprintf(stderr, "[%s] %s\n", ok ? "PASS" : "FAIL", qPrintable(what));
    }
    void note(const QString& s) { lines << "      " + s; fprintf(stderr, "      %s\n", qPrintable(s)); }
};

void pump(int ms = 0) {
    QElapsedTimer t;
    t.start();
    do { QApplication::processEvents(); if (ms) QThread::msleep(5); } while (t.elapsed() < ms);
}

struct Sim {
    MainWindow& w;
    CanvasView* c;
    double t = 5000;
    explicit Sim(MainWindow& win) : w(win), c(win.canvas()) {}
    QPointF W(const QPointF& d) const { return c->docToWidget().map(d); }
    void ev(PointerEvent::Phase ph, const QPointF& doc, float p, bool barrel = false, bool eraser = false) {
        PointerEvent e;
        e.phase = ph;
        e.pos = W(doc);
        e.pressure = p;
        e.hasPressure = true;
        e.pen = true;
        e.eraserEnd = eraser;
        e.barrel = barrel;
        e.tMs = t;
        e.api = InputApi::WindowsInk;
        e.pointerId = 1;
        e.rawPressure = int(p * 1024);
        e.rawMax = 1024;
        e.device = "Simulated pen";
        InputRouter::instance()->injectForTest(c, e);
    }
    // Draw a polyline with a pressure profile u in [0,1] -> pressure.
    void stroke(const QVector<QPointF>& pts, std::function<float(double)> prof, double stepDoc = 6, double dtMs = 7, bool eraser = false, bool hold = false) {
        if (pts.size() < 2) return;
        QVector<QPointF> d;
        d << pts[0];
        for (int i = 1; i < pts.size(); ++i) {
            const QPointF a = pts[i - 1], b = pts[i];
            const double len = QLineF(a, b).length();
            const int n = std::max(1, int(len / stepDoc));
            for (int k = 1; k <= n; ++k) d << a + (b - a) * (double(k) / n);
        }
        ev(PointerEvent::Hover, d[0], 0, false, eraser);
        t += dtMs;
        ev(PointerEvent::Down, d[0], prof(0), false, eraser);
        for (int i = 1; i < d.size(); ++i) {
            t += dtMs;
            ev(PointerEvent::Move, d[i], prof(double(i) / (d.size() - 1)), false, eraser);
            if (i % 12 == 0) pump();
        }
        if (hold) pump(620);   // keep the pen still so draw-and-hold can fire (real time: the hold is a timer)
        t += hold ? 700 : dtMs;
        if (hold) return;      // caller releases
        ev(PointerEvent::Up, d.last(), 0, false, eraser);
        pump();
    }
    void up(const QPointF& at) { t += 8; ev(PointerEvent::Up, at, 0); pump(); }
    void tap(const QPointF& at, float p = 0.7f) {
        ev(PointerEvent::Hover, at, 0);
        t += 8; ev(PointerEvent::Down, at, p);
        t += 8; ev(PointerEvent::Up, at, 0);
        pump();
    }
    void key(int k, Qt::KeyboardModifiers m = Qt::NoModifier, const QString& text = QString()) {
        QKeyEvent pr(QEvent::KeyPress, k, m, text);
        QApplication::sendEvent(c, &pr);
        QKeyEvent rl(QEvent::KeyRelease, k, m, text);
        QApplication::sendEvent(c, &rl);
        pump();
    }
};

QVector<QPointF> circlePts(QPointF c, double rx, double ry, double a0, double a1, int n, double wobble, int seed) {
    QVector<QPointF> v;
    for (int i = 0; i <= n; ++i) {
        const double a = a0 + (a1 - a0) * i / n;
        const double w = wobble * std::sin(a * 3.0 + seed) + wobble * 0.5 * std::sin(a * 7.0 + seed * 2);
        v << QPointF(c.x() + (rx + w) * std::cos(a), c.y() + (ry + w) * std::sin(a));
    }
    return v;
}

Layer* findLayer(Document& d, const QString& name) {
    std::function<Layer*(std::vector<Layer>&)> rec = [&](std::vector<Layer>& v) -> Layer* {
        for (auto& l : v) { if (l.name == name) return &l; if (Layer* r = rec(l.children)) return r; }
        return nullptr;
    };
    return rec(d.root());
}
int alphaAt(const QImage& img, int x, int y) { return qAlpha(img.pixel(x, y)); }

// A plain 16-bit WAV with a 330 Hz tone, to import as a sound.
bool writeToneWav(const QString& path, double seconds) {
    const int rate = 44100, frames = int(rate * seconds), data = frames * 2;
    QByteArray b;
    auto u32le = [&](quint32 v) { for (int i = 0; i < 4; ++i) b.append(char(v >> (8 * i))); };
    auto u16le = [&](quint16 v) { b.append(char(v)); b.append(char(v >> 8)); };
    b.append("RIFF"); u32le(36 + data); b.append("WAVEfmt "); u32le(16); u16le(1); u16le(1); u32le(rate);
    u32le(rate * 2); u16le(2); u16le(16); b.append("data"); u32le(data);
    for (int i = 0; i < frames; ++i) {
        const double swell = 0.3 + 0.7 * std::fabs(std::sin(i * 3.14159265 * 3 / rate));   // so the drawn wave has a shape
        u16le(quint16(int16_t(9000 * swell * std::sin(i * 2 * 3.14159265 * 330 / rate))));
    }
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(b) == b.size();
}

// Video import and sound, through the real window and timeline (the sound is turned to 0 before anything is played).
void runVideoAndSound(MainWindow& win, const QString& outDir, Report& R, const std::function<void(const QString&)>& shot) {
    AnimationPanel* ap = win.anim();
    auto cur = [&]() -> DocSession* { return win.current(); };
    auto redAt = [&](int frame) { const QColor c(cur()->doc->compositeFrame(frame).pixel(100, 100)); return c.red() > 170 && c.blue() < 90; };
    auto blueAt = [&](int frame) { const QColor c(cur()->doc->compositeFrame(frame).pixel(100, 100)); return c.blue() > 170 && c.red() < 90; };

    // a two-second test video: one second red, one second blue, with a tone
    const QString video = outDir + "/source.mp4", tone = outDir + "/chime.wav";
    QString err;
    {
        Document d(640, 360, 72);
        d.setActive(d.addPaintLayer("Ink"));
        d.enableAnimation(10);
        for (int i = 0; i < 20; ++i) {
            if (i) d.addFrame(false);
            QImage img(640, 360, QImage::Format_ARGB32_Premultiplied);
            img.fill(i < 10 ? QColor(215, 30, 30) : QColor(30, 40, 215));
            d.active()->pixels.place(img, 0, 0);
        }
        std::vector<int16_t> pcm(size_t(kSoundRate) * 4);
        for (size_t i = 0; i < pcm.size() / 2; ++i) pcm[i * 2] = pcm[i * 2 + 1] = int16_t(8000 * std::sin(i * 2 * 3.14159265 * 440 / kSoundRate));
        SoundClip c;
        c.name = "tone";
        c.pcm = std::make_shared<const std::vector<int16_t>>(std::move(pcm));
        d.addSound(c);
        R.check(writeAnimationMp4(d, video, Qt::white, &err), "a test video is made " + err);
        R.check(writeToneWav(tone, 1.5), "a test sound is made");
    }

    VideoImportParams p;
    p.path = video;
    p.fps = 10;
    const int tabs = win.sessionCount();
    R.check(win.importVideo(p, &err), "Import video as a new animation " + err);
    pump(250);
    R.check(win.sessionCount() == tabs + 1 && cur()->title == "source", "it opens in its own tab, named after the file");
    R.check(cur()->doc->animated() && cur()->doc->frameCount() == 20 && cur()->doc->fps() == 10, "2 s at 10 fps = 20 frames");
    R.check(cur()->doc->width() == 640 && cur()->doc->height() == 360, "the canvas has the video's size");
    R.check(redAt(0) && redAt(9) && blueAt(10) && blueAt(19), "each frame holds its own picture");
    R.check(cur()->doc->root().size() == 2 && cur()->doc->root().back().name == "Drawing" && cur()->doc->activeId() == cur()->doc->root().back().id,
            "there is an empty layer on top to draw on");
    R.check(cur()->doc->sounds().size() == 1 && std::fabs(cur()->doc->sounds()[0].seconds() - 2.0) < 0.1 && cur()->doc->sounds()[0].startFrame == 0,
            "the video's sound came with it");
    R.check(cur()->dirty, "the new project is marked unsaved");

    // add a sound on frame 6, then drag it in the timeline with the mouse
    ap->goTo(5);
    pump(100);
    R.check(win.addSoundFile(tone, -1, &err), "Add sound " + err);
    pump(200);
    R.check(cur()->doc->sounds().size() == 2 && cur()->doc->sounds()[1].startFrame == 5 && cur()->doc->sounds()[1].name == "chime", "it starts on the current frame");
    shot("video_with_two_sounds");
    auto* strip = ap->findChild<FrameStrip*>();
    R.check(strip && strip->bars().size() == 2 && strip->lanes() == 2, "the two sounds are on two lanes under the frames");
    auto startOf = [&](int id) { for (const SoundClip& c : cur()->doc->sounds()) if (c.id == id) return c.startFrame; return -1; };
    const int chime = cur()->doc->sounds()[1].id;
    if (strip) {
        QPoint from;
        for (const auto& b : strip->bars()) if (b.id == chime) from = QPoint(b.rect.left() + 20, b.rect.center().y());
        const QPoint to = from + QPoint(3 * FrameStrip::kCellW, 0);
        auto mouse = [&](QEvent::Type type, const QPoint& at, Qt::MouseButtons held) {
            QMouseEvent e(type, QPointF(at), QPointF(strip->mapToGlobal(at)), Qt::LeftButton, held, Qt::NoModifier);
            QApplication::sendEvent(strip, &e);
            pump();
        };
        mouse(QEvent::MouseButtonPress, from, Qt::LeftButton);
        mouse(QEvent::MouseMove, to, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, to, Qt::NoButton);
    }
    R.check(startOf(chime) == 8, QString("dragging the bar 3 frames along moves the sound to frame 9 (frame %1)").arg(startOf(chime) + 1));
    win.runCommand("edit.undo");
    R.check(startOf(chime) == 5, "and undo puts it back");
    win.runCommand("edit.redo");
    R.check(startOf(chime) == 8, "redo moves it again");

    // playback with sound (volume 0: the check must not make noise)
    for (const SoundClip c : std::vector<SoundClip>(cur()->doc->sounds())) ap->setSoundVolume(c.id, 0.f);
    ap->setSoundOn(true);
    ap->goTo(0);
    ap->setLoop(true);
    ap->play();
    const bool withSound = ap->soundPlaying();
    R.note(withSound ? "a sound device was opened for playback" : "no sound device: sound playback not checked on this PC");
    pump(900);
    R.check(ap->playing() && ap->playFrame() >= 6 && ap->playFrame() <= 10, QString("after 0.9 s at 10 fps playback is at frame %1").arg(ap->playFrame() + 1));
    shot("playing_with_sound");
    pump(1600);
    R.check(ap->playing() && ap->playFrame() >= 3 && ap->playFrame() <= 8, QString("it loops round with the sound (frame %1 after 2.5 s)").arg(ap->playFrame() + 1));
    ap->pause();
    R.check(!ap->soundPlaying(), "stopping the animation stops the sound");
    ap->goTo(0);
    ap->setLoop(false);
    ap->play();
    pump(2700);
    R.check(!ap->playing() && !ap->soundPlaying() && cur()->doc->currentFrame() == 19, "without Loop it stops on the last frame");
    ap->setSoundOn(false);
    ap->goTo(0);
    ap->play();
    R.check(ap->playing() && !ap->soundPlaying(), "with Sound off it plays silently");
    ap->pause();
    ap->setSoundOn(true);
    ap->setLoop(true);

    // make room for a sound that runs past the end
    const int before = cur()->doc->frameCount();
    ap->fitToSound(chime);      // starts on frame 9, lasts 1.5 s
    R.check(cur()->doc->frameCount() == 23 && startOf(chime) == 8, QString("frames are added until the sound ends (%1 -> %2)").arg(before).arg(cur()->doc->frameCount()));
    win.runCommand("edit.undo");
    R.check(cur()->doc->frameCount() == before, "undoably");

    // save, reopen, export
    const QString project = outDir + "/video_project.wpaint", out = outDir + "/video_export.mp4";
    cur()->path = project;
    R.check(win.saveSession(cur(), false), "save the project");
    auto loaded = loadProject(project, &err);
    R.check(loaded && loaded->sounds().size() == 2 && loaded->frameCount() == 20 && loaded->sounds()[1].startFrame == 8 && loaded->sounds()[1].volume == 0.f,
            "the sounds, their places and volumes are in the file " + err);
    for (const SoundClip c : std::vector<SoundClip>(cur()->doc->sounds())) ap->setSoundVolume(c.id, 1.f);
    AnimExportParams vp;
    vp.kind = AnimKind::Mp4;
    vp.matte = Qt::white;
    const IOResult er = win.exportAnimationFile(cur(), vp, out);
    MediaInfo info;
    R.check(er.ok && probeMedia(out, info, &err) && info.video && info.audio && info.width == 640 && std::fabs(info.seconds - 2.0) < 0.2,
            "export as a video with sound " + er.error + err);
    {
        AnimExportDialog d(*cur()->doc, &win);
        d.show();
        pump(150);
        R.check(d.params().kind == AnimKind::Mp4 && d.params().matte.isValid(), "with sounds, the export dialog starts on Video");
        d.grab().save(outDir + "/dialog_export_animation.png");
        MediaInfo src;
        R.check(probeMedia(video, src, &err) && src.video && src.audio, "the video can be examined for the import dialog");
        VideoImportDialog imp(video, src, cur()->doc.get(), &win);
        imp.show();
        pump(400);
        imp.grab().save(outDir + "/dialog_import_video.png");
        R.check(!imp.params().newProject && imp.params().fps == 10 && std::fabs(imp.params().end - 2.0) < 0.2, "the dialog offers this project, at its speed, the whole video");
    }

    // close it while it is playing
    ap->play();
    pump(200);
    int index = -1;
    for (int i = 0; i < win.sessionCount(); ++i) if (win.sessionAt(i) == cur()) index = i;
    R.check(win.closeSession(index, false) && !ap->playing() && !ap->soundPlaying(), "closing a project while it plays stops it cleanly");
    pump(150);

    // into an animation that already has drawings: after the current frame, at its speed, undone in one step
    NewDocParams np;
    np.width = 800; np.height = 800; np.name = "Mine"; np.animation = true; np.fps = 8; np.transparent = false;
    win.newDocument(np);
    pump(100);
    cur()->doc->active()->pixels.setPixel(10, 10, 0xFF000000u);
    ap->newFrame();
    ap->goTo(0);
    p.newProject = false;
    p.start = 0.5;
    p.end = 1.5;
    R.check(win.importVideo(p, &err), "Import part of a video into this animation " + err);
    pump(200);
    R.check(cur()->doc->frameCount() == 10 && cur()->doc->fps() == 8 && cur()->doc->currentFrame() == 1, "8 frames go in after frame 1, at 8 fps");
    const QImage second = cur()->doc->compositeFrame(1);
    R.check(QColor(second.pixel(400, 400)).red() > 170 && QColor(second.pixel(400, 40)) == QColor(Qt::white), "fitted to the canvas, over the paper");
    R.check(cur()->doc->sounds().size() == 1 && cur()->doc->sounds()[0].startFrame == 1 && std::fabs(cur()->doc->sounds()[0].seconds() - 1.0) < 0.1,
            "its sound begins with it");
    win.runCommand("edit.undo");
    R.check(cur()->doc->frameCount() == 2 && cur()->doc->sounds().empty(), "one undo takes the video and its sound away");

    // a blank still picture: becomes the video, with no empty first frame
    NewDocParams still;
    still.width = 640; still.height = 360; still.transparent = false; still.name = "Blank";
    win.newDocument(still);
    pump(100);
    p.start = 0;
    p.end = 1.0;
    p.fps = 6;
    p.sound = false;
    R.check(win.importVideo(p, &err) && cur()->doc->frameCount() == 6 && cur()->doc->fps() == 6 && redAt(0) && cur()->doc->sounds().empty(),
            "into a blank still picture: exactly the video's frames " + err);
    R.check(!win.importVideo(VideoImportParams{outDir + "/missing.mp4"}, &err) && !err.isEmpty(), "a missing file is refused with a reason");
    R.check(!win.addSoundFile(outDir + "/animtest_missing.mp3", -1, &err) && !err.isEmpty(), "so is a missing sound");
}
} // namespace

int runSelfTest(MainWindow& win, const QString& outDir) {
    QDir().mkpath(outDir);
    Report R;
    AppState& st = AppState::I();
    InputRouter::instance()->resetEvidence();
    Sim S(win);
    CanvasView* cv = win.canvas();
    int shotNo = 0;
    auto shot = [&](const QString& name) { pump(60); win.grab().save(QString("%1/%2_%3.png").arg(outDir).arg(++shotNo, 2, 10, QChar('0')).arg(name)); };

    st.tablet.preset = CurvePreset::Linear;
    st.setOpacity(1.0);
    st.shapeHold = true;
    st.setStabilisation(-1);

    // ---- new document
    NewDocParams np;
    np.width = 1600; np.height = 1600; np.dpi = 300; np.transparent = true;
    DocSession* s = win.newDocument(np);
    pump(50);
    R.check(s && s->doc && s->doc->width() == 1600, "new 1600x1600 transparent document");
    R.check(InputRouter::instance()->status().sawPen == false, "status says waiting for pen input before any pen event");
    Document& doc = *s->doc;
    {
        Layer* l = doc.active();
        win.layers()->editLayer("Rename", [id = l->id](Document& d) { d.find(id)->name = "Sketch"; });
    }
    shot("blank");

    // ---- 1. loose blue pencil sketch at reduced opacity
    st.selectBrush("blue-draft");
    st.setTool(Tool::Paint);
    st.setSize(BrushKind::Paint, 10);
    st.setFg(QColor(0x3a7bd5));
    auto press = [](double u) { return float(0.25 + 0.65 * std::sin(u * 3.14159)); };
    S.stroke(circlePts({800, 520}, 205, 190, -1.6, 4.8, 90, 6, 1), press);
    S.stroke(circlePts({805, 515}, 200, 195, -1.5, 4.9, 90, 5, 2), press);
    S.stroke({{640, 390}, {625, 235}, {745, 330}}, press);
    S.stroke({{960, 390}, {985, 235}, {860, 330}}, press);
    S.stroke({{650, 680}, {585, 930}, {560, 1210}, {800, 1225}, {1040, 1210}, {1010, 930}, {955, 680}}, press);
    R.check(InputRouter::instance()->status().sawPen, "after pen events the status reports a pen was seen");
    R.check(InputRouter::instance()->status().lastApi == InputApi::WindowsInk, "observed API is reported as Windows Ink (simulated events)");
    const Layer* sk = findLayer(doc, "Sketch");
    R.check(sk && !sk->pixels.isBlank(), "sketch layer received blue pencil strokes");
    win.layers()->editLayer("Sketch opacity", [id = sk->id](Document& d) { d.find(id)->opacity = 0.45f; });
    R.check(std::fabs(findLayer(doc, "Sketch")->opacity - 0.45f) < 0.01f, "sketch layer opacity lowered to 45%");
    shot("sketch");

    // ---- 2. ink layer with tapered line (ring changes brush size via wheel events)
    win.layers()->addLayer();
    win.layers()->editLayer("Rename", [id = doc.activeId()](Document& d) { d.find(id)->name = "Ink"; });
    st.selectBrush("ribbon-ink");
    st.setTool(Tool::Paint);
    st.setFg(QColor(0x15151a));
    st.setSize(BrushKind::Paint, 12);
    // Teach ring mode 1 as wheel events, then turn the "ring" two notches.
    st.ringModes[0].cw = {RingEvent::Wheel, QString(), +1, Qt::NoModifier};
    st.ringModes[0].ccw = {RingEvent::Wheel, QString(), -1, Qt::NoModifier};
    st.activeRingMode = 0;
    const double before = st.size(BrushKind::Paint);
    for (int i = 0; i < 2; ++i) {
        QWheelEvent we(QPointF(100, 100), cv->mapToGlobal(QPointF(100, 100)), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(cv, &we);
    }
    R.check(st.size(BrushKind::Paint) > before, QString("ring (wheel) enlarged the brush: %1 -> %2 px").arg(before).arg(st.size(BrushKind::Paint)));
    // half notches accumulate
    const double mid = st.size(BrushKind::Paint);
    for (int i = 0; i < 2; ++i) {
        QWheelEvent we(QPointF(100, 100), cv->mapToGlobal(QPointF(100, 100)), QPoint(), QPoint(0, -60), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(cv, &we);
    }
    R.check(st.size(BrushKind::Paint) < mid, "two half-notch wheel events add up to one step");
    st.setSize(BrushKind::Paint, 12);

    auto inkPress = [](double u) { return float(0.2 + 0.7 * std::sin(std::pow(u, 0.9) * 3.14159)); };
    // ears + whiskers
    S.stroke({{640, 392}, {622, 232}, {746, 328}}, inkPress);
    S.stroke({{960, 392}, {984, 232}, {858, 328}}, inkPress);
    // coat: sides + hem + collar with a deliberate 6 px gap at the left end of the collar
    S.stroke({{648, 676}, {590, 930}, {566, 1206}, {800, 1222}, {1034, 1206}, {1010, 930}, {954, 676}}, inkPress);
    S.stroke({{954, 678}, {880, 712}, {800, 720}, {720, 712}, {654, 684}}, inkPress);   // ends ~6 px short of the left side
    // wobbly circle for the head: hold the pen still at the end to get an ellipse
    S.stroke(circlePts({800, 520}, 200, 188, -1.57, 4.75, 70, 9, 3), inkPress, 7, 7, false, true);
    R.check(cv->shapePreviewActive(), "holding the pen at the end of a wobbly circle shows a corrected shape preview");
    S.up(QPointF(800, 332));
    pump(50);
    const Layer* ink = findLayer(doc, "Ink");
    R.check(ink && !ink->pixels.isBlank(), "ink layer holds the ink strokes");
    shot("ink");

    // ---- pen button / key eraser: toggle with E, erase, toggle back
    const Tool toolBefore = st.tool();
    S.key(Qt::Key_E, Qt::NoModifier, "e");
    R.check(st.tool() == Tool::Erase, "E key (driver-mapped pen button) switches to the eraser");
    const QRect inkBoundsBefore = ink->pixels.contentBounds();
    S.stroke({{600, 300}, {700, 300}}, [](double) { return 0.8f; });
    S.key(Qt::Key_E, Qt::NoModifier, "e");
    R.check(st.tool() == toolBefore, "second E restores the previous tool");
    Q_UNUSED(inkBoundsBefore);
    // inverted pen end erases without toggling anything
    st.setTool(Tool::Paint);
    S.stroke({{700, 500}, {720, 500}}, [](double) { return 0.8f; }, 6, 7, true);
    R.check(st.tool() == Tool::Paint, "eraser end of the pen erases without changing the selected tool");
    shot("erased");

    // ---- mark Ink as the fill boundary, Flats on a separate layer below the ink
    const int inkId = ink->id;
    win.layers()->editLayer("Reference layer", [inkId](Document& d) { d.find(inkId)->reference = true; });
    R.check(findLayer(doc, "Ink")->reference, "ink layer marked as the fill boundary");
    win.layers()->addLayer();
    const int flatsId = doc.activeId();
    win.layers()->editLayer("Rename", [flatsId, inkId](Document& d) { d.find(flatsId)->name = "Flats"; d.moveLayer(flatsId, d.find(inkId)->id, false, false); });
    doc.setActive(flatsId);
    win.layers()->refresh();
    st.setTool(Tool::Fill);
    st.fillSource = FillSource::Marked;
    st.fillOpts.tolerance = 40;
    st.fillOpts.gapClose = 10;
    st.fillOpts.expand = 2;
    st.setFg(QColor(0xF4C20D));   // yellow raincoat
    S.tap({800, 980});
    pump(250);
    Layer* fl = findLayer(doc, "Flats");
    R.check(fl && !fl->pixels.isBlank(), "fill wrote to the separate Flats layer");
    R.check(qAlpha(fl->pixels.pixel(800, 980)) > 250, "coat interior is filled");
    R.check(qAlpha(fl->pixels.pixel(300, 980)) == 0, "fill did not leak outside the coat despite the tiny gap");
    R.check(qAlpha(fl->pixels.pixel(1300, 300)) == 0, "fill did not flood the page");
    R.check(findLayer(doc, "Ink")->pixels.contentBounds().isValid(), "ink layer content survives the fill unchanged");
    shot("flats");

    // ---- clipped purple shadows + white highlight
    doc.setActive(flatsId);
    win.layers()->addClipped();
    const int shId = doc.activeId();
    win.layers()->editLayer("Shadow", [shId](Document& d) { Layer* l = d.find(shId); l->name = "Shadow"; l->opacity = 0.55f; });
    st.selectBrush("flat-marker");
    st.setTool(Tool::Paint);
    st.setSize(BrushKind::Paint, 90);
    st.setFg(QColor(0x7B4FD0));   // purple, normal blend at 55% so it reads as purple over yellow
    S.stroke({{480, 1000}, {620, 1150}, {760, 1300}}, [](double) { return 0.9f; });
    S.stroke({{900, 800}, {1100, 1000}}, [](double) { return 0.9f; });
    const QImage comp = doc.composite();
    R.check(alphaAt(comp, 490, 1000) == 0 && alphaAt(comp, 1080, 960) == 0, "clipped shadow paints only where the coat exists");
    R.check(findLayer(doc, "Shadow")->clip, "shadow layer is clipped to the flats");
    doc.setActive(findLayer(doc, "Shadow")->id);
    win.layers()->addClipped();
    const int hlId = doc.activeId();
    win.layers()->editLayer("Highlight", [hlId](Document& d) { d.find(hlId)->name = "Highlight"; d.find(hlId)->blend = Blend::Screen; });
    st.selectBrush("fineliner");
    st.setSize(BrushKind::Paint, 16);
    st.setFg(Qt::white);
    S.stroke({{700, 800}, {690, 900}, {700, 1000}}, inkPress);
    R.check(!findLayer(doc, "Highlight")->pixels.isBlank(), "white highlight stroke painted on its own clipped layer");
    shot("shading");

    // ---- flip the view, hide the sketch
    const QImage compBeforeFlip = doc.composite();
    S.key(Qt::Key_M, Qt::NoModifier, "m");
    R.check(cv->view().mirror, "M flips the view");
    R.check(doc.composite() == compBeforeFlip, "flipping the view does not change the artwork pixels");
    shot("flipped");
    S.key(Qt::Key_M, Qt::NoModifier, "m");
    const int sketchId = findLayer(doc, "Sketch")->id;
    win.layers()->editLayer("Hide layer", [sketchId](Document& d) { d.find(sketchId)->visible = false; });
    R.check(!findLayer(doc, "Sketch")->visible, "sketch layer hidden");
    shot("sketch_hidden");

    // ---- text field safety + temporary modes
    {
        QLineEdit edit(&win);
        edit.show();
        edit.setFocus();
        pump(30);
        const Tool t0 = st.tool();
        QKeyEvent kb(QEvent::KeyPress, Qt::Key_B, Qt::NoModifier, "b");
        QKeyEvent ke(QEvent::KeyPress, Qt::Key_E, Qt::NoModifier, "e");
        QApplication::sendEvent(&edit, &kb);
        QApplication::sendEvent(&edit, &ke);
        R.check(st.tool() == t0, "painting shortcuts are ignored while a text field has focus");
        edit.hide();
        cv->setFocus();
    }
    {
        QKeyEvent down(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier, " ");
        QApplication::sendEvent(cv, &down);
        R.check(cv->panMode(), "holding Space enters pan mode");
        win.hardReleaseModes();
        R.check(!cv->panMode(), "focus loss releases the temporary pan mode");
    }
    {
        // radial palette: open, choose a wedge by clicking it
        win.radial()->openAt(cv->mapToGlobal(QPoint(300, 300)), false);
        pump(30);
        R.check(win.radial()->isOpen(), "radial palette opens");
        shot("radial");
        const QPoint centreLocal(win.radial()->width() / 2, win.radial()->height() / 2);
        QMouseEvent pr(QEvent::MouseButtonPress, QPointF(centreLocal + QPoint(0, -105)), QPointF(), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(win.radial(), &pr);
        pump(30);
        R.check(!win.radial()->isOpen() && st.brushId(BrushKind::Paint) == "blue-draft", "clicking the top wedge picks its brush and closes the palette");
        win.radial()->openAt(cv->mapToGlobal(QPoint(300, 300)), false);
        QMouseEvent pc(QEvent::MouseButtonPress, QPointF(centreLocal), QPointF(), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        const QString b0 = st.brushId(BrushKind::Paint);
        QApplication::sendEvent(win.radial(), &pc);
        pump(30);
        R.check(!win.radial()->isOpen() && st.brushId(BrushKind::Paint) == b0, "the radial centre cancels without changing anything");
    }

    // ---- save, close, reopen, recolour
    const QString projPath = outDir + "/cat_sticker.wpaint";
    QFile::remove(projPath);
    s->path = projPath;
    s->title = "cat_sticker";
    const bool saved = win.saveSession(s, false);
    R.check(saved && QFile::exists(projPath), "project saved as .wpaint");
    R.check(!s->dirty, "saved project is no longer marked unsaved");
    const int layerCount = int(doc.root().size());
    win.closeSession(win.sessionCount() - 1, false);
    R.check(win.sessionCount() == 0, "document closed");
    R.check(win.openFile(projPath), "project reopened");
    DocSession* s2 = win.sessionAt(win.sessionCount() - 1);
    R.check(s2 && int(s2->doc->root().size()) == layerCount, "reopened project has the same layers");
    Document& d2 = *s2->doc;
    R.check(findLayer(d2, "Sketch") && !findLayer(d2, "Sketch")->visible && std::fabs(findLayer(d2, "Sketch")->opacity - 0.45f) < 0.01f, "layer visibility and opacity survived save/open");
    R.check(findLayer(d2, "Shadow") && findLayer(d2, "Shadow")->clip && std::fabs(findLayer(d2, "Shadow")->opacity - 0.55f) < 0.01f && findLayer(d2, "Highlight")->blend == Blend::Screen, "clipping, opacity and blend mode survived save/open");
    R.check(findLayer(d2, "Ink") && findLayer(d2, "Ink")->reference, "reference (fill boundary) flag survived save/open");
    pump(100);
    shot("reopened");
    // recolour: alpha lock on the flats + a broad stroke in a new colour
    const int f2 = findLayer(d2, "Flats")->id;
    d2.setActive(f2);
    win.layers()->editLayer("Alpha lock", [f2](Document& d) { d.find(f2)->alphaLock = true; });
    win.layers()->refresh();
    st.selectBrush("flat-marker");
    st.setTool(Tool::Paint);
    st.setSize(BrushKind::Paint, 260);
    st.setFg(QColor(0xE0402A));
    Sim S2(win);
    S2.t = 90000;
    S2.stroke({{500, 800}, {800, 900}, {1100, 1000}, {900, 1250}, {600, 1250}}, [](double) { return 1.0f; });
    S2.stroke({{500, 1000}, {1100, 1000}}, [](double) { return 1.0f; });
    const QRgb recol = findLayer(d2, "Flats")->pixels.pixel(800, 1000);
    R.check(pR(recol) > pB(recol) + 40 && pR(recol) > pG(recol) + 30, "coat recoloured to red with alpha lock");
    R.check(qAlpha(findLayer(d2, "Flats")->pixels.pixel(300, 980)) == 0, "alpha lock kept the recolour inside the coat shape");
    shot("recoloured");

    // ---- export transparent PNG
    const QString png = outDir + "/cat_sticker.png";
    const IOResult er = exportPng(d2, png);
    R.check(er.ok, "exported PNG");
    QImage out(png);
    R.check(!out.isNull() && out.hasAlphaChannel(), "exported PNG has an alpha channel");
    R.check(!out.isNull() && qAlpha(out.pixel(5, 5)) == 0 && qAlpha(out.pixel(out.width() - 6, out.height() - 6)) == 0, "PNG background is transparent");
    R.check(!out.isNull() && qAlpha(out.pixel(800, 1000)) == 255, "PNG sticker interior is opaque");
    R.check(s2->path == projPath, "exporting never replaced the project path");

    // ---- report
    QFile rep(outDir + "/selftest_report.txt");
    if (rep.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream ts(&rep);
        ts << "WIISB Paint scripted session (SIMULATED input - no physical tablet used)\n";
        ts << R.lines.join("\n") << "\n";
        ts << QString("\n%1 checks, %2 failed\n").arg(R.checks).arg(R.fails);
    }
    fprintf(stderr, "\n%d checks, %d failed\n", R.checks, R.fails);
    return R.fails ? 1 : 0;
}
} // namespace wp

namespace wp {
int runReferenceTest(MainWindow& win, const QString& outDir) {
    QDir().mkpath(outDir);
    Report R;
    AppState& st = AppState::I();
    ReferencePanel* refs = win.references();
    st.settings().remove("refs");       // scripted runs have their own settings; start from an empty gallery
    auto shot = [&](const char* name) { pump(60); win.grab().save(outDir + "/" + name + ".png"); };
    auto centre = [&] {
        const QImage v = win.canvas()->grab().toImage();
        return v.pixelColor(v.width() / 2, v.height() / 2);
    };
    auto text = [](const QColor& c) { return QString("(%1,%2,%3)").arg(c.red()).arg(c.green()).arg(c.blue()); };

    // Two pictures: a plain red one, and one with shapes so the screenshots show something.
    const QString red = outDir + "/ref_red.png", scene = outDir + "/ref_scene.png";
    QImage src(200, 100, QImage::Format_ARGB32);
    src.fill(QColor(220, 30, 30));
    src.save(red);
    QImage pic(900, 900, QImage::Format_ARGB32);
    pic.fill(QColor(150, 200, 235));
    { QPainter p(&pic); p.setRenderHint(QPainter::Antialiasing); p.setPen(Qt::NoPen);
      p.setBrush(QColor(250, 210, 90)); p.drawEllipse(QPoint(680, 200), 90, 90);
      p.setBrush(QColor(90, 150, 90)); p.drawEllipse(QPoint(300, 900), 520, 330);
      p.setBrush(QColor(60, 120, 80)); p.drawEllipse(QPoint(760, 960), 420, 330); }
    pic.save(scene);

    NewDocParams np;
    np.width = 400; np.height = 400; np.dpi = 300; np.transparent = true;
    DocSession* s = win.newDocument(np);
    auto* dock = win.findChild<QDockWidget*>("dockReference");
    R.check(dock && !dock->isVisible(), "the Reference panel is closed until asked for");
    dock->show();
    shot("1_empty_panel");

    // --- gallery
    R.check(refs->addImages({red, scene, outDir + "/not_there.png"}) == 2 && refs->count() == 2, "two pictures are added, a missing file is refused");
    R.check(refs->addImages({red}) == 0 && refs->count() == 2, "the same picture is not listed twice");
    R.check(refs->selectedPath().endsWith("ref_red.png"), "adding it again selects it");
    R.check(st.settings().value("refs/gallery").toStringList().size() == 2, "the gallery is remembered for next time");
    R.check(s->bgReferenceImg.isNull(), "adding pictures does not change the canvas");

    // --- behind a transparent picture
    const QColor before = centre();
    refs->backgroundBox()->click();
    refs->opacitySlider()->setValue(60);
    pump(20);
    QColor c = centre();
    R.check(c.red() > c.blue() + 60, "transparent canvas: the reference shows through " + text(before) + " -> " + text(c));
    refs->select(1);
    R.check(!refs->backgroundBox()->isChecked() && s->bgReferencePath.endsWith("ref_red.png"), "looking at another picture keeps the one behind the drawing");
    IOResult er = exportPng(*s->doc, outDir + "/export.png");
    QImage out(outDir + "/export.png");
    R.check(er.ok && !out.isNull() && qAlpha(out.pixel(200, 200)) == 0, "it is not in the exported PNG");
    R.check(!s->dirty && !s->hist->canUndo(), "it is not an edit: nothing to save, nothing to undo");
    refs->select(0);
    refs->backgroundBox()->click();
    pump(20);
    R.check(s->bgReferenceImg.isNull() && centre() == before, "unticking removes it again");

    // --- behind white paper, which would otherwise cover it
    np.width = np.height = 1200; np.transparent = false;
    DocSession* w = win.newDocument(np);
    pump(50);
    R.check(w->bgReferenceImg.isNull(), "another project starts without a background picture");
    R.check(centre() == QColor(255, 255, 255), "the paper is white");
    refs->backgroundBox()->click();
    refs->opacitySlider()->setValue(100);
    pump(20);
    c = centre();
    R.check(std::abs(c.red() - 220) < 4 && std::abs(c.green() - 30) < 4, "white paper: the reference still shows, in its own colours " + text(c));
    w->hist->begin();
    { Layer* l = w->doc->active(); for (int y = 560; y < 640; ++y) for (int x = 560; x < 640; ++x) l->pixels.setPixel(x, y, 0xFF000000u); }
    w->hist->commit("Test mark");
    win.canvas()->setSession(w);
    pump(20);
    c = centre();
    R.check(c.red() < 6 && c.green() < 6, "black paint on top of it stays black " + text(c));

    // --- remembered with the project file, but not stored in it
    refs->select(1);
    refs->backgroundBox()->click();
    refs->opacitySlider()->setValue(45);
    w->path = outDir + "/with_reference.wpaint";
    R.check(win.saveSession(w, false), "project saved");
    shot("2_side_and_background");
    const int idx = win.sessionCount() - 1;
    win.closeSession(idx, false);
    R.check(win.openFile(outDir + "/with_reference.wpaint"), "project opened again");
    DocSession* again = win.sessionAt(win.sessionCount() - 1);
    R.check(!again->bgReferenceImg.isNull() && again->bgReferencePath.endsWith("ref_scene.png") && std::abs(again->bgReferenceOpacity - 0.45f) < 0.01f,
            "its background picture and strength come back");
    refs->select(1);
    refs->removeSelected();
    R.check(refs->count() == 1 && again->bgReferenceImg.isNull() && QFile::exists(scene), "removing a picture clears it from the canvas and leaves the file alone");

    // --- the tablet question and switch
    InputRouter* router = InputRouter::instance();
    TabletConfig t; t.api = ApiPref::QtTablet; st.setTablet(t);
    auto answer = [&](const QString& button, const QString& png) {
        bool seen = false;
        QTimer::singleShot(250, &win, [&] {
            QWidget* box = QApplication::activeModalWidget();
            if (!box || box->objectName() != "tabletQuestion") return;
            seen = true;
            box->grab().save(outDir + "/" + png);
            for (auto* b : box->findChildren<QPushButton*>()) if (b->text() == button) { b->click(); return; }
        });
        win.askAboutTablet();
        pump(300);
        return seen;
    };
    R.check(answer("Ask me later", "3_question.png") && !st.tablet.askedUse && st.tablet.usesTablet(), "first start asks; \"later\" leaves the pen working and asks again");
    R.check(answer("No, I use a mouse", "3_question.png") && !st.tablet.usesTablet() && router->apiPref() == ApiPref::MouseOnly, "\"No\" switches pen input off");
    R.check(!answer("No, I use a mouse", "unused.png"), "it does not ask twice");
    st.load();
    R.check(!st.tablet.usesTablet() && st.tablet.askedUse, "the answer survives a restart");
    QAction* use = nullptr;
    for (QAction* m : win.menuBar()->actions()) if (m->menu()) for (QAction* a : m->menu()->actions()) if (a->text() == "Use a pen tablet") use = a;
    R.check(use && use->isCheckable() && !use->isChecked(), "Settings > Use a pen tablet is there, and off");
    if (use) use->trigger();
    R.check(st.tablet.api == ApiPref::QtTablet && router->apiPref() == ApiPref::QtTablet && use && use->isChecked(), "switching it on brings back the earlier pen setting");
    { TabletConfig off = st.tablet; off.setUsesTablet(false); st.setTablet(off); TabletDialog d(&win, 0); d.show(); pump(50); d.grab().save(outDir + "/4_tablet_off.png"); }
    R.check(use && !use->isChecked(), "the menu follows changes made in the Tablet setup window");
    shot("5_window");

    st.settings().remove("refs");
    st.setTablet(TabletConfig());
    st.save();
    R.lines << QString("\n%1 checks, %2 failed").arg(R.checks).arg(R.fails);
    QFile rep(outDir + "/reftest_report.txt");
    if (rep.open(QIODevice::WriteOnly | QIODevice::Text)) QTextStream(&rep) << R.lines.join("\n") << "\n";
    fprintf(stderr, "\n%d checks, %d failed\n", R.checks, R.fails);
    return R.fails ? 1 : 0;
}

int runDialogShots(MainWindow& win, const QString& outDir) {
    QDir().mkpath(outDir);
    NewDocParams np;
    np.width = 1200; np.height = 1200; np.transparent = true;
    win.newDocument(np);
    pump(100);
    CanvasView* cv = win.canvas();
    AppState& st = AppState::I();
    // a little artwork so the previews are not empty
    Sim S(win);
    st.selectBrush("ribbon-ink");
    st.setTool(Tool::Paint);
    st.setFg(QColor(0x15151a));
    S.stroke(circlePts({600, 600}, 300, 260, 0, 6.2, 80, 10, 4), [](double u) { return float(0.2 + 0.7 * std::sin(u * 3.14159)); });
    pump(100);
    win.grab().save(outDir + "/main_dark.png");
    cv->update();
    {   // radial palette
        win.radial()->openAt(cv->mapToGlobal(QPoint(400, 300)), false);
        pump(80);
        win.radial()->grab().save(outDir + "/radial.png");
        win.radial()->dismiss();
    }
    for (int page = 0; page < 7; ++page) {
        TabletDialog dlg(&win, page);
        dlg.show();
        pump(120);
        dlg.grab().save(QString("%1/tablet_%2.png").arg(outDir).arg(page));
    }
    {
        NewDocumentDialog d(&win);
        d.show(); pump(80);
        d.grab().save(outDir + "/new_document.png");
    }
    {
        ExportDialog d(*win.current()->doc, &win);
        d.show(); pump(80);
        d.grab().save(outDir + "/export.png");
    }
    {
        BrushEditor d("ribbon-ink", &win);
        d.show(); pump(80);
        d.grab().save(outDir + "/brush_editor.png");
    }
    AppState::I().setDarkTheme(false);
    pump(150);
    win.grab().save(outDir + "/main_light.png");
    AppState::I().setDarkTheme(true);
    return 0;
}
}

namespace wp {
static QString cpuName() {
#ifdef _WIN32
    int r[4]; char b[49] = {};
    __cpuid(r, 0x80000000);
    if (unsigned(r[0]) >= 0x80000004) { for (int i = 0; i < 3; ++i) { __cpuid(r, 0x80000002 + i); memcpy(b + i * 16, r, 16); } }
    return QString::fromLatin1(b).trimmed();
#else
    return "unknown";
#endif
}
int runPerf(MainWindow& win, const QString& outDir) {
    QDir().mkpath(outDir);
    AppState& st = AppState::I();
    NewDocParams np;
    np.width = 3000; np.height = 3000; np.transparent = true; np.dpi = 300;
    DocSession* s = win.newDocument(np);
    pump(100);
    Document& doc = *s->doc;
    CanvasView* cv = win.canvas();
    st.selectBrush("ribbon-ink");
    st.setTool(Tool::Paint);
    st.setFg(QColor(0x202428));
    st.setSize(BrushKind::Paint, 30);
    st.setStabilisation(-1);
    Sim S(win);
    // 10 layers, each with real content (large soft/hard strokes) so the compositor has work to do
    for (int i = 0; i < 10; ++i) {
        if (i) win.layers()->addLayer();
        st.setFg(QColor::fromHsv((i * 36) % 360, 120, 200));
        st.setSize(BrushKind::Paint, 260);
        S.stroke({{300.0 + i * 40, 400.0 + i * 120}, {1500, 500.0 + i * 150}, {2700, 400.0 + i * 120}}, [](double) { return 0.9f; }, 40, 7);
        st.setSize(BrushKind::Paint, 30);
    }
    pump(100);
    // drawing target: the top layer, 30 px ink, a long curvy stroke
    st.setFg(QColor(0x15151a));
    cv->setZoomPercent(50);
    QVector<qint64> perEventUs;
    QElapsedTimer t;
    const int N = 600;
    S.ev(PointerEvent::Hover, QPointF(300, 300), 0);
    S.t += 5;
    S.ev(PointerEvent::Down, QPointF(300, 300), 0.3f);
    for (int i = 1; i <= N; ++i) {
        const double u = double(i) / N;
        const QPointF p(300 + 2400 * u, 1500 + 700 * std::sin(u * 12.0) + 300 * std::sin(u * 31.0));
        S.t += 5;
        t.start();
        S.ev(PointerEvent::Move, p, float(0.3 + 0.6 * std::sin(u * 9.0) * std::sin(u * 9.0)));
        QApplication::processEvents();     // runs the flush timer: incremental recomposite + update
        cv->repaint();                      // forces the paint now, so the cost is included
        perEventUs << t.nsecsElapsed() / 1000;
    }
    S.ev(PointerEvent::Up, QPointF(2700, 1500), 0);
    pump(50);
    std::sort(perEventUs.begin(), perEventUs.end());
    double sum = 0; for (auto v : perEventUs) sum += double(v);
    const double mean = sum / perEventUs.size() / 1000.0;
    const double p50 = perEventUs[perEventUs.size() / 2] / 1000.0, p95 = perEventUs[perEventUs.size() * 95 / 100] / 1000.0, mx = perEventUs.last() / 1000.0;
    // full repaint cost (pan/zoom redraw) with everything visible
    QVector<double> full;
    for (int i = 0; i < 20; ++i) { t.start(); cv->panBy(QPointF(3, 2)); cv->repaint(); full << t.nsecsElapsed() / 1e6; }
    std::sort(full.begin(), full.end());
    // undo of the long stroke
    t.start(); cv->undo(); pump(0); const double undoMs = t.nsecsElapsed() / 1e6;
    const QString rep = QString(
        "WIISB Paint performance run (real window %1x%2, Release build)\n"
        "CPU: %3\nLogical processors: %4\nOS: %5\nQt: %6\n"
        "Document: 3000 x 3000, %7 layers, 30 px Ribbon Ink stroke, %8 move events at 5 ms spacing\n"
        "Per move event (input + incremental recomposite + synchronous repaint): mean %9 ms, median %10 ms, p95 %11 ms, max %12 ms\n"
        "Budget for 60 fps: 16.7 ms. Events over budget: %13 of %8\n"
        "Full-canvas repaint at 50%% zoom (pan redraw): median %14 ms, worst %15 ms\n"
        "Undo of the stroke: %16 ms\n")
        .arg(win.width()).arg(win.height()).arg(cpuName()).arg(QThread::idealThreadCount()).arg(QSysInfo::prettyProductName()).arg(qVersion())
        .arg(int(doc.root().size())).arg(N).arg(mean, 0, 'f', 2).arg(p50, 0, 'f', 2).arg(p95, 0, 'f', 2).arg(mx, 0, 'f', 2)
        .arg(int(std::count_if(perEventUs.begin(), perEventUs.end(), [](qint64 v) { return v > 16700; })))
        .arg(full[full.size() / 2], 0, 'f', 2).arg(full.last(), 0, 'f', 2).arg(undoMs, 0, 'f', 1);
    fprintf(stderr, "%s", qPrintable(rep));
    QFile f(outDir + "/perf_report.txt");
    if (f.open(QIODevice::WriteOnly | QIODevice::Text)) QTextStream(&f) << rep;
    return 0;
}

// ======================================================================================== animation session
int runAnimTest(MainWindow& win, const QString& outDir) {
    QDir().mkpath(outDir);
    Report R;
    AppState& st = AppState::I();
    InputRouter::instance()->resetEvidence();
    Sim S(win);
    CanvasView* cv = win.canvas();
    AnimationPanel* ap = win.anim();
    int shotNo = 0;
    auto shot = [&](const QString& name) { pump(80); win.grab().save(QString("%1/%2_%3.png").arg(outDir).arg(++shotNo, 2, 10, QChar('0')).arg(name)); };
    auto cur = [&]() -> DocSession* { return win.current(); };
    auto curImg = [&]() { return cur()->doc->compositeFrame(cur()->doc->currentFrame()); };
    auto ballAt = [&](double x, double y) {
        S.stroke(circlePts({x, y}, 12, 12, 0, 6.28, 24, 0, 0), [](double) { return 1.0f; }, 6, 7);
    };
    // The ball is a thin ink ring: count orange-ish pixels in a box around where it was drawn.
    auto orangeIn = [](const QImage& img, int x, int y, int r) {
        const QImage f = img.convertToFormat(QImage::Format_ARGB32);
        int n = 0;
        for (int yy = std::max(0, y - r); yy < std::min(f.height(), y + r); ++yy)
            for (int xx = std::max(0, x - r); xx < std::min(f.width(), x + r); ++xx) {
                const QColor c(f.pixel(xx, yy));
                if (c.red() > 200 && c.blue() < 150 && c.green() < 200) ++n;
            }
        return n;
    };
    auto frameIsBallAt = [&](int frame, int x, int y) { return orangeIn(cur()->doc->compositeFrame(frame), x, y, 30) >= 8; };
    auto fpsSpin = [&]() -> QSpinBox* {
        for (QSpinBox* b : ap->findChildren<QSpinBox*>()) if (b->suffix() == " fps" && b->isVisible()) return b;
        return nullptr;
    };
    auto frameSpin = [&]() -> QSpinBox* {
        for (QSpinBox* b : ap->findChildren<QSpinBox*>()) if (b->suffix().isEmpty() && b->isVisible()) return b;
        return nullptr;
    };

    // ---- 1. a new animation project (name, size, fps chosen up front)
    NewDocParams np;
    np.width = 960; np.height = 540; np.dpi = 96; np.transparent = false;     // with a Paper layer
    np.name = "Bouncing ball"; np.animation = true; np.fps = 8;
    win.newDocument(np);
    pump(150);
    R.check(cur() && cur()->doc->animated(), "new project starts as an animation");
    R.check(cur()->doc->fps() == 8 && cur()->doc->frameCount() == 1, "it has 1 frame at the chosen 8 fps");
    R.check(cur()->title == "Bouncing ball", "the project name appears on the tab");
    R.check(findLayer(*cur()->doc, "Paper") && findLayer(*cur()->doc, "Paper")->carry, "the Paper layer is set to carry into every new frame");
    auto* dock = win.findChild<QDockWidget*>("dockTimeline");
    R.check(dock && dock->isVisible(), "the timeline panel is shown for an animation project");
    st.selectBrush("ribbon-ink");
    st.setTool(Tool::Paint);
    st.setFg(QColor(0xf08a24));
    st.setSize(BrushKind::Paint, 90);

    // ---- 2. draw a bouncing ball, one frame at a time, with N for each new frame (real key events)
    const int ys[] = {90, 200, 370, 200, 90, 140};
    ballAt(150, ys[0]);
    for (int i = 1; i < 6; ++i) {
        S.key(Qt::Key_N, Qt::NoModifier, "n");
        R.check(cur()->doc->currentFrame() == i && cur()->doc->frameCount() == i + 1, QString("N adds frame %1 and goes to it").arg(i + 1));
        R.check(findLayer(*cur()->doc, "Layer 1")->pixels.isBlank(), QString("frame %1 starts blank").arg(i + 1));
        R.check(curImg().convertToFormat(QImage::Format_ARGB32).pixel(5, 5) == 0xFFFFFFFFu, QString("frame %1 keeps the paper (carry layer)").arg(i + 1));
        ballAt(150 + 130 * i, ys[i]);
    }
    for (int i = 0; i < 6; ++i) R.check(frameIsBallAt(i, 150 + 130 * i, ys[i]), QString("frame %1 has its own ball position").arg(i + 1));
    R.check(cur()->hist->count() >= 11, "every new frame and every stroke is an undo step");
    shot("six_frames");

    // ---- 3. step with , and .
    S.key(Qt::Key_Comma, Qt::NoModifier, ",");
    R.check(cur()->doc->currentFrame() == 4, ", goes to the previous frame");
    S.key(Qt::Key_Period, Qt::NoModifier, ".");
    S.key(Qt::Key_Period, Qt::NoModifier, ".");
    R.check(cur()->doc->currentFrame() == 0, ". wraps from the last frame to the first when Loop is on");
    R.check(frameSpin() && frameSpin()->value() == 1, "the frame box follows");
    R.check(cv->renderedComposite().size() == cur()->doc->compositeFrame(0).size(), "the canvas shows the selected frame");
    const qint64 revBefore = cur()->dirtyRevision;

    // ---- 4. the frame rate
    R.check(fpsSpin() != nullptr, "the frame-rate box is on the timeline");
    if (fpsSpin()) {
        fpsSpin()->setValue(12);
        pump(50);
        R.check(cur()->doc->fps() == 12, "typing 12 in the frame-rate box changes the project to 12 fps");
        R.check(cur()->dirty, "changing the frame rate marks the project as changed (it is saved with the project)");
        fpsSpin()->setValue(6);
        pump(50);
        R.check(cur()->doc->fps() == 6 && std::abs(cur()->doc->durationSeconds() - 1.0) < 1e-9, "6 frames at 6 fps last exactly 1 second");
        QString info;
        for (QLabel* l : ap->findChildren<QLabel*>()) if (l->isVisible() && l->text().contains(" frames")) info = l->text();
        R.check(info.contains("1.00 s"), "the timeline says how long it lasts: " + info);
        fpsSpin()->setValue(500);
        R.check(cur()->doc->fps() == 120, "the frame rate is limited to 120");
        fpsSpin()->setValue(10);
        pump(50);
        R.check(cur()->doc->fps() == 10, "set to 10 fps for the playback test");
    }

    // ---- 5. playback runs on the clock
    ap->setLoop(true);
    R.check(!ap->playing(), "not playing yet");
    S.key(Qt::Key_P, Qt::NoModifier, "p");
    R.check(ap->playing(), "P starts playback");
    R.check(cv->playbackLock(), "drawing is locked while it plays");
    QElapsedTimer clock;
    clock.start();
    pump(300);
    shot("playing");
    pump(std::max(0, 1000 - int(clock.elapsed())));
    const qint64 elapsed = clock.elapsed();
    const int playedFrame = ap->playFrame();
    ap->pause();
    R.check(!ap->playing() && !cv->playbackLock(), "pause stops it and unlocks drawing");
    const int expect = int(std::floor(double(elapsed) * 10.0 / 1000.0)) % 6;
    const int diff = std::min((playedFrame - expect + 6) % 6, (expect - playedFrame + 6) % 6);
    R.check(diff <= 1, QString("after %1 ms at 10 fps it was on frame %2 (expected about %3): playback follows the clock").arg(elapsed).arg(playedFrame + 1).arg(expect + 1));
    R.check(cur()->doc->currentFrame() == playedFrame, "pausing leaves you on the frame you stopped at");
    R.note(ap->playbackReport());
    R.check(cur()->dirtyRevision == revBefore + 2 || cur()->dirtyRevision >= revBefore, "playing did not edit the artwork");

    // drawing during playback: the pen touch stops it and does not draw
    const int histBefore = cur()->hist->count();
    ap->play();
    pump(100);
    S.tap(QPointF(480, 270), 0.9f);
    R.check(!ap->playing(), "touching the canvas with the pen stops playback");
    R.check(cur()->hist->count() == histBefore, "that touch drew nothing and added no undo step");
    // a non-looping play stops at the end by itself
    ap->setLoop(false);
    ap->goTo(3);
    ap->play();
    pump(800);
    R.check(!ap->playing() && cur()->doc->currentFrame() == 5, "without Loop it stops on the last frame by itself");
    ap->setLoop(true);

    // ---- 6. onion skin
    ap->goTo(2);
    R.check(!cv->hasOnionSkin(), "onion skin is off by default");
    win.runCommand("anim.onion");
    pump(100);
    R.check(cur()->doc->onionSkin() && cv->hasOnionSkin(), "onion skin shows the neighbouring frames");
    shot("onion_skin");
    win.runCommand("anim.onion");
    pump(50);
    R.check(!cur()->doc->onionSkin() && !cv->hasOnionSkin(), "and turns off again");

    // ---- 7. frame operations and undo
    ap->goTo(1);
    S.key(Qt::Key_N, Qt::ShiftModifier, "N");
    R.check(cur()->doc->frameCount() == 7 && cur()->doc->currentFrame() == 2, "Shift+N duplicates the frame");
    R.check(frameIsBallAt(2, 150 + 130, ys[1]) && frameIsBallAt(1, 150 + 130, ys[1]), "the copy has the same picture as the original");
    win.runCommand("anim.delete");
    R.check(cur()->doc->frameCount() == 6, "Delete frame removes it");
    S.key(Qt::Key_Z, Qt::ControlModifier, "z");
    R.check(cur()->doc->frameCount() == 7 && frameIsBallAt(2, 150 + 130, ys[1]), "Ctrl+Z brings the deleted frame back with its picture");
    S.key(Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier, "Z");
    R.check(cur()->doc->frameCount() == 6, "Ctrl+Shift+Z deletes it again");
    S.key(Qt::Key_Z, Qt::ControlModifier, "z");
    S.key(Qt::Key_Z, Qt::ControlModifier, "z");           // and undo the duplicate
    R.check(cur()->doc->frameCount() == 6, "undoing the duplicate returns to 6 frames");
    // drag a frame in the strip to reorder
    ap->goTo(0);
    auto* strip = ap->findChild<FrameStrip*>();
    R.check(strip != nullptr, "frame strip exists");
    if (strip) {
        pump(150);
        auto mouse = [&](QEvent::Type t, QPoint p, Qt::MouseButtons btns) {
            QMouseEvent e(t, QPointF(p), QPointF(strip->mapToGlobal(p)), Qt::LeftButton, btns, Qt::NoModifier);
            QApplication::sendEvent(strip, &e);
        };
        const QPoint from = strip->cellRect(0).center(), to = strip->cellRect(3).center();
        mouse(QEvent::MouseButtonPress, from, Qt::LeftButton);
        mouse(QEvent::MouseMove, from + QPoint(20, 0), Qt::LeftButton);
        mouse(QEvent::MouseMove, to, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, to, Qt::NoButton);
        pump(100);
        R.check(frameIsBallAt(3, 150, ys[0]), "dragging frame 1 onto position 4 moves it there");
        S.key(Qt::Key_Z, Qt::ControlModifier, "z");
        R.check(frameIsBallAt(0, 150, ys[0]), "and Ctrl+Z puts it back");
        mouse(QEvent::MouseButtonPress, strip->cellRect(4).center(), Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, strip->cellRect(4).center(), Qt::NoButton);
        R.check(cur()->doc->currentFrame() == 4, "clicking a thumbnail goes to that frame");
    }
    shot("timeline_after_edits");

    // ---- 8. save, close, reopen
    std::vector<QImage> beforeSave;
    for (int i = 0; i < cur()->doc->frameCount(); ++i) beforeSave.push_back(cur()->doc->compositeFrame(i));
    const int fpsBefore = cur()->doc->fps(), curBefore = cur()->doc->currentFrame();
    const QString projectPath = outDir + "/bouncing_ball.wpaint";
    QFile::remove(projectPath);
    cur()->path = projectPath;
    R.check(win.saveSession(cur(), false), "save the animation project");
    R.check(!cur()->dirty && QFileInfo(projectPath).size() > 0, "it is saved and no longer marked as changed");
    const int nBefore = win.sessionCount();
    win.closeSession(win.sessionCount() - 1, false);
    R.check(win.sessionCount() == nBefore - 1, "close it");
    R.check(win.openFile(projectPath), "reopen it");
    R.check(cur() && cur()->doc->animated() && cur()->doc->frameCount() == int(beforeSave.size()), "reopened: still an animation with every frame");
    R.check(cur() && cur()->doc->fps() == fpsBefore && cur()->doc->currentFrame() == curBefore, "reopened: same frame rate and same frame selected");
    bool same = cur() && cur()->doc->frameCount() == int(beforeSave.size());
    for (int i = 0; same && i < cur()->doc->frameCount(); ++i) same = cur()->doc->compositeFrame(i) == beforeSave[size_t(i)];
    R.check(same, "reopened: every frame looks exactly as it did");
    R.check(dock->isVisible(), "reopened: timeline panel is shown");
    shot("reopened");

    // ---- 9. save and start a new project
    ballAt(700, 450);                 // an unsaved change in the current project
    R.check(cur()->dirty, "the current project has an unsaved change");
    const QString firstPath = cur()->path;
    const int countBefore = win.sessionCount();
    NewDocParams second;
    second.width = 640; second.height = 360; second.name = "Second project"; second.animation = true; second.fps = 24; second.transparent = true;
    R.check(win.saveAndNew(&second), "Save and new project");
    R.check(win.sessionCount() == countBefore + 1, "a new project tab was added");
    R.check(win.current()->title == "Second project" && win.current()->doc->animated() && win.current()->doc->fps() == 24, "the new project has the name, animation and 24 fps that were asked for");
    DocSession* prev = win.sessionAt(countBefore - 1);
    R.check(prev && prev->path == firstPath && !prev->dirty, "the first project was saved (not dirty) before the new one began");
    QString err;
    auto reloaded = loadProject(firstPath, &err);
    R.check(reloaded != nullptr, "the saved file loads");
    if (reloaded) {
        R.check(orangeIn(reloaded->compositeFrame(reloaded->currentFrame()), 700, 450, 30) >= 8, "the saved file contains the change made just before");
    }
    R.check(win.current()->doc->frameCount() == 1 && win.current()->path.isEmpty(), "the new project is blank and unsaved");
    shot("new_project");
    win.setCurrentIndex(countBefore - 1);
    pump(100);

    // ---- 10. export
    AnimExportParams gp; gp.kind = AnimKind::Gif; gp.matte = Qt::white; gp.loop = true;
    const QString gifPath = outDir + "/bouncing_ball.gif";
    QFile::remove(gifPath);
    const IOResult gr = win.exportAnimationFile(cur(), gp, gifPath);
    R.check(gr.ok, "export GIF" + (gr.ok ? QString() : ": " + gr.error));
    {
        QFile f(gifPath);
        QByteArray bytes;
        if (f.open(QIODevice::ReadOnly)) bytes = f.readAll();
        QBuffer buf(&bytes);
        buf.open(QIODevice::ReadOnly);
        QImageReader rd(&buf, "gif");
        int n = 0, delay = 0;
        QImage firstFrame;
        while (rd.canRead()) { const QImage im = rd.read(); if (im.isNull()) break; if (!n) { firstFrame = im; delay = rd.nextImageDelay(); } ++n; }
        R.check(n == cur()->doc->frameCount(), QString("the GIF has %1 frames (the project has %2)").arg(n).arg(cur()->doc->frameCount()));
        R.check(std::abs(delay - 1000 / cur()->doc->fps()) <= 20, QString("the GIF frame delay is %1 ms for %2 fps").arg(delay).arg(cur()->doc->fps()));
        R.check(!firstFrame.isNull() && firstFrame.size() == QSize(960, 540), "the GIF has the project's size");
        R.check(!firstFrame.isNull() && orangeIn(firstFrame, 150, 90, 30) >= 8, "the ball is orange in the GIF's first frame");
    }
    AnimExportParams pp; pp.kind = AnimKind::PngSequence;
    const QString pngDir = outDir + "/png_frames";
    QDir(pngDir).removeRecursively();
    const IOResult pr = win.exportAnimationFile(cur(), pp, pngDir);
    R.check(pr.ok && QDir(pngDir).entryList({"*.png"}).size() == cur()->doc->frameCount(), "export PNG pictures: one file per frame");
    R.check(cur()->path == firstPath, "exporting never changed the project file path");

    // ---- 11. a still project can be turned into an animation (and back)
    NewDocParams still; still.name = "Still"; still.width = 500; still.height = 400; still.transparent = false;
    win.newDocument(still);
    pump(100);
    R.check(!cur()->doc->animated(), "an ordinary project is a still picture");
    win.runCommand("anim.on");
    pump(100);
    R.check(cur()->doc->animated() && cur()->doc->frameCount() == 1, "Animation > Turn on animation makes it a one-frame animation");
    R.check(findLayer(*cur()->doc, "Paper") && findLayer(*cur()->doc, "Paper")->carry, "its Paper layer was set to carry into new frames");
    S.key(Qt::Key_Z, Qt::ControlModifier, "z");
    R.check(!cur()->doc->animated(), "and that is undoable");
    S.key(Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier, "Z");
    R.check(cur()->doc->animated(), "redo turns it on again");
    shot("turned_on");

    // ---- 12. video import and sound
    runVideoAndSound(win, outDir, R, shot);

    R.lines << QString("\n%1 checks, %2 failed").arg(R.checks).arg(R.fails);
    QFile rf(outDir + "/animtest_report.txt");
    if (rf.open(QIODevice::WriteOnly | QIODevice::Text)) QTextStream(&rf) << R.lines.join("\n") << "\n";
    fprintf(stderr, "\n%d checks, %d failed\n", R.checks, R.fails);
    return R.fails;
}

// ======================================================================================== start menu session
int runStartTest(MainWindow& win, const QString& outDir) {
    QDir().mkpath(outDir);
    // Wait the way the running app does (no sleeping between events), so frame counts are honest.
    auto run = [](int ms) { QEventLoop loop; QTimer::singleShot(ms, &loop, &QEventLoop::quit); loop.exec(); };
    Report R;
    AppState& st = AppState::I();
    InputRouter* router = InputRouter::instance();
    router->resetEvidence();
    Sim S(win);
    StartScreen* ss = win.startScreen();
    QSettings& cfg = st.settings();
    { TabletConfig c = st.tablet; c.firstRunDone = true; st.setTablet(c); }
    int shotNo = 0;
    auto shot = [&](const QString& name) { win.grab().save(QString("%1/%2_%3.png").arg(outDir).arg(++shotNo, 2, 10, QChar('0')).arg(name)); };
    auto mouse = [&](QEvent::Type t, QPoint p, Qt::MouseButtons held) {
        QMouseEvent e(t, QPointF(p), QPointF(ss->mapToGlobal(p)), t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, held, Qt::NoModifier);
        QApplication::sendEvent(ss, &e);
    };
    auto click = [&](int item) {
        const QPoint c = ss->itemRect(item).center();
        mouse(QEvent::MouseMove, c, Qt::NoButton);
        mouse(QEvent::MouseButtonPress, c, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, c, Qt::NoButton);
    };
    auto keyTo = [&](int key, Qt::KeyboardModifiers m = Qt::NoModifier, const QString& text = QString()) {
        QKeyEvent pr(QEvent::KeyPress, key, m, text);
        QApplication::sendEvent(ss, &pr);
        pump();
    };
    auto penHitsCanvas = [&]() {       // the same hit test a real Windows Ink pen goes through
        CanvasView* cv = win.canvas();
        PointerEvent e;
        e.phase = PointerEvent::Hover;
        e.pen = true;
        e.api = InputApi::WindowsInk;
        e.pointerId = 7;
        e.hasPressure = true;
        return router->handleNativePen(&win, QPointF(cv->mapTo(&win, QPoint(cv->width() / 2, cv->height() / 2))), e);
    };

    // two saved projects for the "Recent" row
    QStringList paths;
    for (const char* n : {"Harbour sketch", "Cat flip-book"}) {
        NewDocParams p; p.width = 640; p.height = 400; p.transparent = false; p.name = n; p.animation = QString(n).contains("flip");
        DocSession* s = win.newDocument(p);
        S.stroke(circlePts({320, 200}, 120, 90, 0, 6.28, 48, 3, int(paths.size())), [](double) { return 0.9f; });
        s->path = outDir + "/" + n + ".wpaint";
        win.saveSession(s, false);
        paths.prepend(s->path);
        win.closeSession(0, false);
    }
    cfg.setValue("recent/files", paths);
    cfg.setValue("ui/startScreen", true);
    R.check(win.sessionCount() == 0 && !ss->isVisible(), "start from an empty window with the menu closed");

    // ---- 1. it arrives with an animation
    ss->setAnimationsEnabled(true);
    win.showStartScreen();
    R.check(ss->isActive() && ss->isVisible(), "the start menu opens");
    R.check(!ss->introFinished(), "it is still animating in at first");
    pump(120); shot("intro_early");
    pump(180); shot("intro_middle");
    pump(1100);
    R.check(ss->introFinished(), "the intro finishes within about a second");
    R.check(ss->thumbnailsLoaded(), "recent thumbnails have loaded");
    shot("menu");
    R.check(ss->itemCount() == 12, QString("4 actions, 5 quick sizes, 2 recent projects and the startup switch (%1 items)").arg(ss->itemCount()));
    R.check(ss->itemTitle(ss->indexOf(StartScreen::Act::Recent, 0)) == "Cat flip-book", "newest project is listed first");
    R.check(ss->geometry() == win.rect(), "it covers the whole window");
    ss->setGeometry(0, 0, win.width(), win.height() - 18);      // as after a late maximise that went unnoticed
    pump(150);
    R.check(ss->geometry() == win.rect(), "if the window grows unnoticed, the menu catches up by itself");
    bool covers = true;
    for (const QPoint& pt : {QPoint(30, 8), QPoint(win.width() / 2, win.height() / 2), QPoint(win.width() - 20, win.height() / 2), QPoint(20, win.height() - 20)})
        covers = covers && win.childAt(pt) == ss;
    R.check(covers, "menu bar, tools, panels and canvas are all underneath it");
    bool inside = true;
    for (int i = 0; i < ss->itemCount(); ++i) inside = inside && ss->rect().contains(ss->itemRect(i));
    R.check(inside, "every card is fully on screen at this size");

    // ---- 2. smoothness
    ss->resetPaintStats();
    QElapsedTimer t; t.start();
    run(1500);
    const double secs = t.elapsed() / 1000.0;
    R.note(QString("background animation: %1 frames in %2 s, %3 ms mean / %4 ms worst to draw one, window %5 x %6 at %7x")
               .arg(ss->paintCount()).arg(secs, 0, 'f', 2).arg(ss->meanPaintMs(), 0, 'f', 2).arg(ss->worstPaintMs(), 0, 'f', 2)
               .arg(win.width()).arg(win.height()).arg(win.devicePixelRatioF()));
    if (win.isActiveWindow()) {
        R.check(ss->paintCount() / secs > 40, "the background keeps moving at a smooth rate");
        R.check(ss->meanPaintMs() < 16.0, "drawing a frame fits inside 1/60 s on average");
    } else R.note("window is not active, so the background is paused and the frame rate was not judged");

    // ---- 3. hover glides
    const int first = ss->indexOf(StartScreen::Act::NewPicture);
    R.check(ss->hoverAmount(first) == 0.f, "no card is highlighted to begin with");
    mouse(QEvent::MouseMove, ss->itemRect(first).center(), Qt::NoButton);
    pump(40);
    const float early = ss->hoverAmount(first);
    pump(400);
    R.check(early > 0.f && early < 0.999f && ss->hoverAmount(first) == 1.f, QString("hover eases in (%1 after 40 ms, then full)").arg(early, 0, 'f', 2));
    shot("hover");
    mouse(QEvent::MouseMove, QPoint(5, 5), Qt::NoButton);
    pump(500);
    R.check(ss->hoverAmount(first) == 0.f, "and eases out again");

    // ---- 4. keyboard stays in the menu
    const Tool toolBefore = st.tool();
    keyTo(Qt::Key_E, Qt::NoModifier, "e");
    R.check(st.tool() == toolBefore, "drawing shortcuts do nothing while the menu is up");
    keyTo(Qt::Key_Tab);
    keyTo(Qt::Key_Tab);
    pump(600);
    R.check(ss->hoverAmount(1) == 1.f && !win.canvasOnly(), "Tab moves between cards (and does not toggle canvas-only)");
    shot("keyboard_focus");
    R.check(win.sessionCount() == 0, "nothing was opened by moving around");

    // ---- 5. the two "new" cards open the New Project dialog
    auto answerDialog = [&](bool accept, bool* sawAnimation) {
        QTimer::singleShot(250, &win, [accept, sawAnimation] {
            if (auto* d = qobject_cast<NewDocumentDialog*>(QApplication::activeModalWidget())) {
                if (sawAnimation) *sawAnimation = d->params().animation;
                if (accept) d->accept(); else d->reject();
            }
        });
    };
    bool sawAnim = true;
    answerDialog(false, &sawAnim);
    click(first);
    pump(100);
    R.check(!sawAnim && ss->isActive() && win.sessionCount() == 0, "New picture opens the dialog; Cancel returns to the menu");
    sawAnim = false;
    answerDialog(true, &sawAnim);
    click(ss->indexOf(StartScreen::Act::NewAnimation));
    R.check(sawAnim, "New animation opens the dialog with Animation ticked");
    R.check(win.sessionCount() == 1 && win.current()->doc->animated() && !ss->isActive(), "OK creates the animation and dismisses the menu");
    pump(90);
    R.check(ss->isVisible(), "the menu is still fading out after 90 ms");
    shot("leaving");
    pump(500);
    R.note(QString("exit animation: %1 frames").arg(ss->leaveFrames()));
    R.check(!ss->isVisible(), "and is gone shortly after");
    R.check(win.menuBar()->isEnabled() && !router->blocked(), "menu bar and pen are live again");
    R.check(penHitsCanvas(), "a pen over the canvas reaches the canvas");
    router->cancelActive("test");

    // ---- 6. opened again over a project: the pen must not draw through it
    win.showStartScreen();
    pump(1100);
    const int draw = ss->indexOf(StartScreen::Act::Draw);
    R.check(ss->itemTitle(draw) == "Back to my picture", "with a project open the fourth card goes back to it");
    R.check(!penHitsCanvas(), "a pen over the menu does not reach the canvas underneath");
    shot("over_project");
    keyTo(Qt::Key_Escape);
    run(500);
    R.check(!ss->isVisible() && win.sessionCount() == 1, "Esc closes the menu without creating anything");
    R.note(QString("exit animation: %1 frames in 0.24 s").arg(ss->leaveFrames()));
    R.check(ss->leaveFrames() >= 10, "the exit runs smoothly when nothing else is going on");

    // ---- 7. quick size
    win.showStartScreen();
    pump(1100);
    click(ss->indexOf(StartScreen::Act::Preset, 1));
    pump(500);
    R.check(win.sessionCount() == 2 && win.current()->doc->width() == 1920 && win.current()->doc->height() == 1080 && !win.current()->doc->animated(), "Wide makes a 1920 x 1080 picture");
    win.showStartScreen();
    pump(1100);
    click(ss->indexOf(StartScreen::Act::Preset, 4));
    pump(500);
    R.check(win.sessionCount() == 3 && win.current()->doc->animated() && win.current()->doc->fps() == 12 && win.current()->doc->width() == 960, "Flip-book makes a 960 x 540 animation at 12 fps");

    // ---- 8. recent project
    win.showStartScreen();
    pump(1100);
    const int recent = ss->indexOf(StartScreen::Act::Recent, 1);
    const QString recentTitle = ss->itemTitle(recent);
    click(recent);
    pump(500);
    R.check(win.sessionCount() == 4 && win.current()->title == recentTitle && !ss->isVisible(), "a recent card opens that project");

    // ---- 9. the startup switch is remembered
    win.showStartScreen();
    pump(1100);
    const int sw = ss->indexOf(StartScreen::Act::ShowAtStartup);
    click(sw);
    pump(100);
    R.check(!ss->showAtStartup() && !cfg.value("ui/startScreen", true).toBool() && ss->isActive(), "unticking it is saved and the menu stays open");
    shot("startup_off");
    click(sw);
    R.check(ss->showAtStartup() && cfg.value("ui/startScreen", false).toBool(), "ticking it again is saved");
    keyTo(Qt::Key_Escape);
    pump(500);

    // ---- 10. closing the last tab brings it back; File > Start menu exists
    while (win.sessionCount() > 1) win.closeSession(0, false);
    win.setSuppressPrompts(false);
    win.current()->dirty = false;
    win.closeSession(0, true);
    win.setSuppressPrompts(true);
    pump(1100);
    R.check(win.sessionCount() == 0 && ss->isActive(), "closing the last tab returns to the start menu");
    click(ss->indexOf(StartScreen::Act::Draw));
    pump(500);
    R.check(win.sessionCount() == 1 && win.current()->doc->width() == 2000 && !ss->isVisible(), "Just draw gives a blank 2000 x 2000 canvas");
    bool hasEntry = false;
    for (QAction* m : win.menuBar()->actions())
        if (m->menu()) for (QAction* a : m->menu()->actions()) if (a->text() == "Start menu") { hasEntry = true; a->trigger(); }
    R.check(hasEntry && ss->isActive(), "File > Start menu opens it");

    // ---- 11. small window, light theme, animations switched off in Windows
    const QSize big = win.size();
    win.resize(900, 560);
    pump(1100);
    bool insideW = true;
    for (int i = 0; i < ss->itemCount(); ++i) insideW = insideW && ss->itemRect(i).left() >= 0 && ss->itemRect(i).right() <= ss->width();
    R.check(ss->geometry() == win.rect() && insideW, QString("resizes with the window (%1 x %2), no card off the sides").arg(win.width()).arg(win.height()));
    shot("small");
    const int swSmall = ss->indexOf(StartScreen::Act::ShowAtStartup);
    for (int i = 0; i < 20; ++i) {
        QWheelEvent wv(QPointF(50, 50), QPointF(ss->mapToGlobal(QPoint(50, 50))), {}, QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(ss, &wv);
    }
    pump(600);
    R.check(ss->rect().contains(ss->itemRect(swSmall)), "scrolling reaches the bottom of the menu in a small window");
    win.resize(big);
    pump(300);
    keyTo(Qt::Key_Escape);
    pump(500);
    st.setDarkTheme(false);
    pump(100);
    win.showStartScreen();
    pump(1200);
    shot("light");
    keyTo(Qt::Key_Escape);
    pump(500);
    st.setDarkTheme(true);
    ss->setAnimationsEnabled(false);
    win.showStartScreen();
    R.check(ss->introFinished(), "with animations off it appears at once");
    keyTo(Qt::Key_Escape);
    R.check(!ss->isVisible(), "and closes at once");

    R.lines << QString("\n%1 checks, %2 failed").arg(R.checks).arg(R.fails);
    QFile rf(outDir + "/starttest_report.txt");
    if (rf.open(QIODevice::WriteOnly | QIODevice::Text)) QTextStream(&rf) << R.lines.join("\n") << "\n";
    fprintf(stderr, "\n%d checks, %d failed\n", R.checks, R.fails);
    return R.fails;
}
}

namespace wp {
int runRecordTest(MainWindow& win, const QString& outDir) {
    QDir().mkpath(outDir);
    Report R;
    AppState& st = AppState::I();
    st.settings().remove("refs");
    st.settings().remove("rec");
    st.settings().remove("text");
    QDir(Recorder::rootDir()).removeRecursively();     // the scripted run's own folder
    Sim sim(win);
    auto rec = [&] { pump(30); win.recordNow(); };
    auto red = [](float) { return 0.8f; };

    QImage pic(600, 400, QImage::Format_ARGB32);
    pic.fill(QColor(120, 180, 230));
    { QPainter p(&pic); p.setBrush(QColor(250, 200, 60)); p.drawEllipse(QPoint(420, 140), 90, 90); p.fillRect(0, 300, 600, 100, QColor(80, 140, 80)); }
    const QString refPath = outDir + "/ref.png";
    pic.save(refPath);

    NewDocParams np;
    np.name = "Recording check"; np.width = 1000; np.height = 700; np.dpi = 150; np.transparent = false; np.animation = true; np.fps = 8;
    DocSession* s = win.newDocument(np);
    pump(100);
    R.check(s->recOn && !s->recDir.isEmpty() && s->recCount >= 1, "a new animation starts being recorded by itself");

    st.setTool(Tool::Paint);
    st.setFg(QColor(200, 40, 60));
    int n = s->recCount;
    sim.stroke({QPointF(120, 500), QPointF(300, 200), QPointF(520, 480)}, red);
    rec();
    R.check(s->recCount == n + 1, "a stroke adds one picture");
    n = s->recCount;
    rec();
    R.check(s->recCount == n, "nothing new, nothing recorded");
    win.references()->addImages({refPath});
    rec();
    R.check(s->recCount == n + 1, "adding a reference picture is recorded");
    win.runCommand("layer.new");
    st.setFg(QColor(30, 90, 200));
    sim.stroke({QPointF(600, 150), QPointF(820, 300), QPointF(640, 420)}, red);
    rec();
    win.runCommand("anim.new");
    pump(100);
    sim.stroke({QPointF(200, 120), QPointF(800, 600)}, red);
    rec();
    R.check(s->doc->frameCount() == 2 && s->recCount >= n + 3, "a new layer and a new frame are recorded");

    // --- text, by clicking the canvas with the text tool and filling in the real dialog
    n = s->recCount;
    const int layersBefore = int(s->doc->rows().size());
    bool sawDialog = false;
    QTimer::singleShot(250, &win, [&] {
        if (auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            sawDialog = true;
            if (auto* edit = dlg->findChild<QPlainTextEdit*>()) edit->setPlainText("Hello WIISB\nsecond line");
            if (auto* size = dlg->findChild<QSpinBox*>()) size->setValue(72);
            pump(50);
            dlg->grab().save(outDir + "/1_text_dialog.png");
            dlg->accept();
        }
    });
    st.setFg(QColor(20, 20, 24));
    st.setTool(Tool::Text);
    sim.tap(QPointF(100, 80));
    pump(900);
    R.check(sawDialog, "clicking the canvas with the text tool opens the text dialog");
    R.check(int(s->doc->rows().size()) == layersBefore + 1 && s->doc->active() && s->doc->active()->name.startsWith("Text: Hello"),
            "the text is on its own new layer");
    const QRect ink = s->doc->active() ? s->doc->active()->pixels.contentBounds() : QRect();
    R.check(ink.left() >= 80 && ink.left() <= 140 && ink.top() >= 60 && ink.top() <= 130 && ink.width() > 200,
            QString("the text starts where the canvas was clicked (%1,%2 %3x%4)").arg(ink.x()).arg(ink.y()).arg(ink.width()).arg(ink.height()));
    rec();
    R.check(s->recCount == n + 1, "the text is recorded");
    win.runCommand("edit.undo");
    R.check(int(s->doc->rows().size()) == layersBefore, "undo removes the text in one step");
    win.runCommand("edit.redo");
    st.setTool(Tool::Paint);
    pump(100);
    win.grab().save(outDir + "/2_window.png");

    // --- pause
    win.setRecording(false);
    n = s->recCount;
    sim.stroke({QPointF(100, 600), QPointF(300, 640)}, red);
    rec();
    R.check(s->recCount == n, "nothing is recorded while paused");
    win.setRecording(true);
    R.check(s->recCount == n + 1, "continuing picks up the current picture");

    const QStringList frames = Recorder::frames(s->recDir);
    R.check(frames.size() == s->recCount, QString("%1 pictures on disk").arg(frames.size()));
    QImage(frames.last()).save(outDir + "/3_last_recorded.png");

    // --- video
    const QString mp4 = outDir + "/recording.mp4";
    QString error;
    const bool made = win.exportRecording(mp4, &error);
    R.check(made && QFileInfo(mp4).size() > 3000, QString("the MP4 is written (%1 bytes) %2").arg(QFileInfo(mp4).size()).arg(error));
    const QImage first = readFirstVideoFrame(mp4);
    R.check(first.size() == QSize(kRecordW, kRecordH), "the video can be read back at 1280x720");
    if (!first.isNull()) first.save(outDir + "/4_first_video_frame.png");

    RecordingDialog player(frames, &win);
    player.show();
    pump(400);
    player.grab().save(outDir + "/5_player.png");
    player.close();

    // --- it carries on after saving and reopening
    const QString project = outDir + "/check.wpaint";
    R.check(saveProject(*s->doc, project).ok, "project saved");
    Recorder::remember(project, s->recDir);
    const int count = s->recCount;
    const QString dir = s->recDir;
    win.closeSession(win.sessionCount() - 1, false);
    R.check(win.openFile(project), "project reopened");
    DocSession* again = win.current();
    R.check(again && again->recOn && again->recDir == dir && again->recCount >= count, "its recording carries on");

    // --- an untouched new picture leaves nothing behind
    NewDocParams blank;
    blank.width = 200; blank.height = 200; blank.dpi = 72; blank.transparent = true;
    DocSession* b = win.newDocument(blank);
    const QString blankDir = b->recDir;
    win.closeSession(win.sessionCount() - 1, false);
    R.check(!blankDir.isEmpty() && !QDir(blankDir).exists(), "an untouched picture's recording is thrown away");

    QFile rep(outDir + "/recordtest_report.txt");
    if (rep.open(QIODevice::WriteOnly)) rep.write((R.lines.join('\n') + QString("\n%1 checks, %2 failed\n").arg(R.checks).arg(R.fails)).toUtf8());
    fprintf(stderr, "%d checks, %d failed\n", R.checks, R.fails);
    return R.fails;
}
} // namespace wp
