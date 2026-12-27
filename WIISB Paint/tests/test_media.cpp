// Video and sound through Windows' decoders and encoders: files are made here, then read back.
#include "harness.h"
#include "ui/Media.h"
#include "ui/SoundPlayer.h"
#include "ui/VideoImport.h"
#include "ui/VideoWriter.h"
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QTemporaryDir>
#include <QThread>
#include <cmath>
#include <cstring>

using namespace wp;

namespace {
SoundClip tone(double seconds, int startFrame) {
    auto pcm = std::make_shared<std::vector<int16_t>>(size_t(seconds * kSoundRate) * 2);
    for (size_t i = 0; i < pcm->size() / 2; ++i) (*pcm)[i * 2] = (*pcm)[i * 2 + 1] = int16_t(12000 * std::sin(i * 2 * 3.14159265 * 440 / kSoundRate));
    SoundClip c;
    c.name = "tone";
    c.startFrame = startFrame;
    c.pcm = pcm;
    return c;
}
// 20 frames at 10 fps: a second of "left red, right blue", then a second of green; a tone during the second second.
Document film() {
    Document d(320, 180, 72);
    d.setActive(d.addPaintLayer("Ink"));
    d.enableAnimation(10);
    for (int i = 0; i < 20; ++i) {
        if (i) d.addFrame(false);
        QImage img(320, 180, QImage::Format_ARGB32_Premultiplied);
        img.fill(QColor(0, 200, 0));
        if (i < 10) {
            QPainter p(&img);
            p.fillRect(0, 0, 160, 180, QColor(220, 0, 0));
            p.fillRect(160, 0, 160, 180, QColor(0, 0, 220));
        }
        d.active()->pixels.place(img, 0, 0);
    }
    d.addSound(tone(1.0, 10));
    return d;
}
bool near(QRgb c, int r, int g, int b) { return std::abs(qRed(c) - r) < 45 && std::abs(qGreen(c) - g) < 45 && std::abs(qBlue(c) - b) < 45; }
double loudness(const std::vector<int16_t>& s, double from, double to) {
    double sum = 0;
    size_t n = 0;
    for (size_t i = size_t(from * kSoundRate); i < size_t(to * kSoundRate) && i * 2 < s.size(); ++i, ++n) sum += double(s[i * 2]) * s[i * 2];
    return n ? std::sqrt(sum / double(n)) : 0;
}
std::vector<QImage> pictures(const QString& file, double start, double fps, int count) {
    std::vector<QImage> out;
    QString err;
    const bool ok = readVideoFrames(file, start, fps, count, [&](int, const QImage& img) { out.push_back(img); return true; }, &err);
    CHECK_MSG(ok, "%s", err.toUtf8().constData());
    return out;
}
// Marks the video track as lying on its side (a quarter turn clockwise to show it), the way phones record portrait.
bool turnOnItsSide(const QString& from, const QString& to) {
    QFile in(from);
    if (!in.open(QIODevice::ReadOnly)) return false;
    QByteArray bytes = in.readAll();
    auto put = [&](qsizetype at, quint32 v) { for (int i = 0; i < 4; ++i) bytes[at + i] = char(v >> (24 - 8 * i)); };
    for (qsizetype i = bytes.indexOf("tkhd"); i >= 0; i = bytes.indexOf("tkhd", i + 4)) {
        const qsizetype matrix = i + 4 + (bytes[i + 4] == 1 ? 52 : 40);
        if (matrix + 44 > bytes.size() || (bytes[matrix + 36] == 0 && bytes[matrix + 37] == 0)) continue;   // no width: the sound track
        const quint32 values[9] = {0, 0x00010000u, 0, 0xFFFF0000u, 0, 0, 180u << 16, 0, 0x40000000u};
        for (int k = 0; k < 9; ++k) put(matrix + k * 4, values[k]);
        QFile out(to);
        return out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size();
    }
    return false;
}
QByteArray wav(int rate, int channels, double seconds, int amplitude) {
    const int frames = int(rate * seconds), data = frames * channels * 2;
    QByteArray b;
    auto u32le = [&](quint32 v) { for (int i = 0; i < 4; ++i) b.append(char(v >> (8 * i))); };
    auto u16le = [&](quint16 v) { b.append(char(v)); b.append(char(v >> 8)); };
    b.append("RIFF"); u32le(36 + data); b.append("WAVEfmt "); u32le(16); u16le(1); u16le(channels); u32le(rate);
    u32le(rate * channels * 2); u16le(channels * 2); u16le(16); b.append("data"); u32le(data);
    for (int i = 0; i < frames; ++i) {
        const int16_t v = int16_t(amplitude * std::sin(i * 2 * 3.14159265 * 300 / rate));
        for (int c = 0; c < channels; ++c) u16le(quint16(v));
    }
    return b;
}
}

TEST(media_an_exported_animation_has_its_pictures_and_sound_at_the_right_times) {
    QTemporaryDir dir;
    const QString mp4 = dir.filePath("film.mp4");
    const Document d = film();
    QString err;
    CHECK_MSG(writeAnimationMp4(d, mp4, Qt::white, &err), "%s", err.toUtf8().constData());
    MediaInfo info;
    CHECK_MSG(probeMedia(mp4, info, &err), "%s", err.toUtf8().constData());
    CHECK(info.video && info.audio);
    CHECK_EQ(info.width, 320);
    CHECK_EQ(info.height, 180);
    CHECK_NEAR(info.seconds, 2.0, 0.15);
    CHECK_NEAR(info.fps, 10.0, 0.2);

    const auto all = pictures(mp4, 0, 10, 20);
    CHECK_EQ(int(all.size()), 20);
    if (all.size() == 20) {
        CHECK(near(all[0].pixel(40, 90), 220, 0, 0));      // red on the left: not flipped, not swapped
        CHECK(near(all[0].pixel(280, 90), 0, 0, 220));
        CHECK(near(all[9].pixel(40, 90), 220, 0, 0));
        CHECK(near(all[10].pixel(40, 90), 0, 200, 0));
        CHECK(near(all[19].pixel(280, 160), 0, 200, 0));
    }
    const auto later = pictures(mp4, 1.3, 10, 2);          // starting part of the way in
    CHECK(later.size() == 2 && near(later[0].pixel(40, 90), 0, 200, 0));
    const auto slow = pictures(mp4, 0, 5, 10);             // every other picture
    CHECK(slow.size() == 10 && near(slow[4].pixel(40, 90), 220, 0, 0) && near(slow[5].pixel(40, 90), 0, 200, 0));
    const auto fast = pictures(mp4, 0.8, 30, 12);          // more often than the video has pictures: repeats
    CHECK(fast.size() == 12 && near(fast[5].pixel(40, 90), 220, 0, 0) && near(fast[6].pixel(40, 90), 0, 200, 0));

    std::vector<int16_t> s;
    CHECK_MSG(readAudio(mp4, 0, 0, s, &err), "%s", err.toUtf8().constData());
    CHECK_NEAR(double(s.size() / 2) / kSoundRate, 2.0, 0.15);
    CHECK(loudness(s, 0.1, 0.9) < 200);                    // silent until the sound's frame
    CHECK(loudness(s, 1.15, 1.85) > 5000);
    CHECK_MSG(readAudio(mp4, 1.25, 0.5, s, &err), "%s", err.toUtf8().constData());
    CHECK_EQ(s.size(), size_t(kSoundRate));                // half a second, left and right
    CHECK(loudness(s, 0.0, 0.5) > 5000);
}
TEST(media_portrait_video_recorded_on_its_side_comes_out_upright) {
    QTemporaryDir dir;
    QString err;
    CHECK(writeAnimationMp4(film(), dir.filePath("a.mp4"), Qt::white, &err));
    CHECK(turnOnItsSide(dir.filePath("a.mp4"), dir.filePath("b.mp4")));
    MediaInfo info;
    CHECK_MSG(probeMedia(dir.filePath("b.mp4"), info, &err), "%s", err.toUtf8().constData());
    CHECK_EQ(info.width, 180);
    CHECK_EQ(info.height, 320);
    const auto shot = pictures(dir.filePath("b.mp4"), 0, 1, 1);
    if (shot.size() == 1) {   // a quarter turn clockwise: what was on the left is now on top
        CHECK(near(shot[0].pixel(90, 40), 220, 0, 0));
        CHECK(near(shot[0].pixel(90, 280), 0, 0, 220));
    }
}
TEST(media_odd_and_large_canvases_export) {
    QTemporaryDir dir;
    QString err;
    for (const QSize size : {QSize(963, 541), QSize(2000, 2000), QSize(40, 30), QSize(1080, 2400)}) {
        Document d(size.width(), size.height(), 72);
        d.setActive(d.addPaintLayer("p", -1, 0xFF2060A0u));
        d.enableAnimation(3);              // very slow: pictures are repeated in the file
        d.addFrame(true);
        const QString file = dir.filePath("c.mp4");
        CHECK_MSG(writeAnimationMp4(d, file, Qt::white, &err), "%dx%d %s", size.width(), size.height(), err.toUtf8().constData());
        MediaInfo info;
        CHECK_MSG(probeMedia(file, info, &err), "%dx%d %s", size.width(), size.height(), err.toUtf8().constData());
        CHECK_MSG(std::max(info.width, info.height) <= 1920, "%dx%d", info.width, info.height);
        CHECK_NEAR(info.seconds, 2.0 / 3.0, 0.1);
        const auto shot = pictures(file, 0, 1, 1);
        CHECK(shot.size() == 1 && near(shot[0].pixel(shot[0].width() / 2, shot[0].height() / 2), 0x20, 0x60, 0xA0));
    }
}
TEST(media_sound_files_are_converted_to_one_format) {
    QTemporaryDir dir;
    QFile f(dir.filePath("mono.wav"));
    CHECK(f.open(QIODevice::WriteOnly));
    f.write(wav(22050, 1, 1.0, 10000));
    f.close();
    std::vector<int16_t> s;
    QString err;
    CHECK_MSG(readAudio(f.fileName(), 0, 0, s, &err), "%s", err.toUtf8().constData());
    CHECK_NEAR(double(s.size() / 2), double(kSoundRate), 600.0);
    CHECK_NEAR(loudness(s, 0.1, 0.9), 10000 / std::sqrt(2.0), 900.0);
    bool same = true;
    for (size_t i = 0; i + 1 < s.size(); i += 2) same = same && std::abs(s[i] - s[i + 1]) < 4;
    CHECK(same);                                          // mono is heard on both sides
    MediaInfo info;
    CHECK(probeMedia(f.fileName(), info, &err));
    CHECK(info.audio && !info.video);
    const QString system = "C:/Windows/Media/Alarm01.wav";
    if (QFileInfo::exists(system)) CHECK(readAudio(system, 0, 0, s, &err) && !s.empty());
}
TEST(media_files_that_are_not_media_are_refused_politely) {
    QTemporaryDir dir;
    QFile f(dir.filePath("notes.mp4"));
    CHECK(f.open(QIODevice::WriteOnly));
    f.write("this is not a video at all");
    f.close();
    MediaInfo info;
    QString err;
    CHECK(!probeMedia(f.fileName(), info, &err));
    CHECK(!err.isEmpty());
    std::vector<int16_t> s;
    CHECK(!readAudio(f.fileName(), 0, 0, s, &err) && !err.isEmpty());
    CHECK(!probeMedia(dir.filePath("nowhere.mp4"), info, &err));
}
TEST(media_import_plan_keeps_within_frames_and_memory) {
    MediaInfo info;
    info.video = true;
    info.width = 1920; info.height = 1080; info.fps = 30; info.seconds = 600;
    VideoImportParams p;
    p.fps = 12; p.start = 0; p.end = 2;
    VideoImportPlan plan = planVideoImport(info, p, nullptr);
    CHECK(plan.problem.isEmpty());
    CHECK_EQ(plan.frames, 24);
    CHECK_EQ(plan.canvas.width(), 1280);
    CHECK_EQ(plan.canvas.height(), 720);
    CHECK_EQ(plan.bytes, qint64(24) * 15 * qint64(kTileBytes));
    p.end = 0;                                             // ten minutes of it
    CHECK(!planVideoImport(info, p, nullptr).problem.isEmpty());
    p.start = 3; p.end = 3;
    CHECK(!planVideoImport(info, p, nullptr).problem.isEmpty());
    // into an animation that already has frames: its speed and canvas are kept
    Document d(800, 800, 72);
    d.setActive(d.addPaintLayer("Ink"));
    d.enableAnimation(8);
    d.addFrame(false);
    p.start = 0; p.end = 2; p.fps = 30;
    plan = planVideoImport(info, p, &d);
    CHECK_EQ(plan.fps, 8);
    CHECK_EQ(plan.frames, 16);
    CHECK_EQ(plan.picture.width(), 800);
    CHECK_EQ(plan.picture.height(), 450);
}
TEST(media_sound_plays_and_loops_on_this_pc) {
    SoundPlayer player;
    const std::vector<int16_t> silence(size_t(kSoundRate) / 2 * 2, 0);   // half a second of nothing: no noise
    if (!player.start(silence, 0, false)) { std::printf("  (no sound device: playback not checked)\n"); return; }
    QThread::msleep(300);
    CHECK(player.seconds() > 0.1 && player.seconds() <= 0.5);
    player.stop();
    CHECK(!player.active());
    CHECK(player.start(std::vector<int16_t>(9600, 0), 2400, true));      // a tenth of a second, round and round
    QThread::msleep(500);
    CHECK(player.seconds() > 0.25);
    player.stop();
    CHECK(!player.start(silence, size_t(kSoundRate), false));            // beginning past the end
}
