// Sound in animations (mixing, timing, undo, saving) and putting pictures in as new frames.
#include "harness.h"
#include "helpers.h"
#include "core/ProjectIO.h"
#include <QImage>
#include <QTemporaryDir>

using namespace wp;

namespace {
SoundClip clipOf(int pairs, int16_t level, int startFrame = 0, float volume = 1.f, const char* name = "beep") {
    SoundClip c;
    c.name = name;
    c.startFrame = startFrame;
    c.volume = volume;
    c.pcm = std::make_shared<const std::vector<int16_t>>(size_t(pairs) * 2, level);
    return c;
}
struct Film {
    Document doc{300, 200, 72};
    History hist{&doc};
    Film(int frames = 1) {
        const int paper = doc.addPaintLayer("Paper", -1, 0xFFFFFFFFu);
        doc.find(paper)->carry = true;
        doc.setActive(doc.addPaintLayer("Ink"));
        doc.enableAnimation(10);
        for (int i = 1; i < frames; ++i) doc.addFrame(false);
        doc.gotoFrame(0);
    }
};
Surface solid(int w, int h, u32 colour) {
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(colour);
    Surface s(w, h, 0);
    s.place(img, 0, 0);
    return s;
}
u32 at(const Document& d, int frame, int x, int y) { return reinterpret_cast<const u32*>(d.compositeFrame(frame).constScanLine(y))[x]; }
}

TEST(sound_mix_starts_on_its_frame_scales_and_clips) {
    // 4 frames at 10 fps = 0.4 s = 19200 pairs
    auto out = mixSounds({clipOf(48000, 1000, 2)}, 4, 10);
    CHECK_EQ(out.size(), size_t(19200 * 2));
    CHECK_EQ(out[9599 * 2], 0);
    CHECK_EQ(out[9600 * 2], 1000);        // frame 3 begins
    CHECK_EQ(out[19199 * 2 + 1], 1000);   // cut at the end of the animation
    CHECK_EQ(mixSounds({clipOf(100, 1000, 0, 0.5f)}, 4, 10)[0], 500);
    CHECK_EQ(mixSounds({clipOf(100, 30000), clipOf(100, 30000)}, 4, 10)[0], 32767);
    CHECK_EQ(mixSounds({clipOf(100, -30000), clipOf(100, -30000)}, 4, 10)[0], -32768);
    CHECK_EQ(mixSounds({clipOf(100, 1000)}, 4, 10)[200], 0);   // past the end of the clip
    CHECK_EQ(mixSounds({clipOf(100, 1000, 9)}, 4, 10)[0], 0);  // starts after the last frame: left out
}
TEST(sound_add_move_volume_and_remove_are_undoable) {
    Film f(5);
    f.hist.begin();
    const int id = f.doc.addSound(clipOf(4800, 100, 3));
    CHECK(id > 0);
    CHECK(f.hist.commit("Add sound"));     // a change to sound alone is still a step
    f.hist.begin();
    CHECK(f.doc.moveSound(id, 1));
    CHECK(f.hist.commit("Move sound"));
    f.hist.begin();
    CHECK(!f.doc.moveSound(id, 1));
    CHECK(!f.hist.commit("nothing"));
    f.hist.begin();
    CHECK(f.doc.setSoundVolume(id, 9.f));
    CHECK_NEAR(f.doc.sounds()[0].volume, 2.0, 0.001);
    CHECK(f.hist.commit("Volume"));
    f.hist.begin();
    CHECK(f.doc.removeSound(id));
    CHECK(f.hist.commit("Remove sound"));
    CHECK(f.doc.sounds().empty());
    std::vector<uint64_t> dirty; bool all = false;
    CHECK(f.hist.undo(&dirty, &all));
    CHECK_EQ(int(f.doc.sounds().size()), 1);
    CHECK(f.hist.undo(&dirty, &all));
    CHECK(f.hist.undo(&dirty, &all));
    CHECK_EQ(f.doc.sounds()[0].startFrame, 3);
    CHECK(f.hist.undo(&dirty, &all));
    CHECK(f.doc.sounds().empty());
    CHECK(f.hist.redo(&dirty, &all));
    CHECK_EQ(int(f.doc.sounds().size()), 1);
    CHECK(f.doc.moveSound(id, 99));
    CHECK_EQ(f.doc.sounds()[0].startFrame, 4);   // held inside the animation
}
TEST(sound_limits_and_stills) {
    Document still(10, 10, 72);
    still.addPaintLayer("a");
    CHECK_EQ(still.addSound(clipOf(10, 1)), -1);
    Film f;
    CHECK_EQ(f.doc.addSound(SoundClip()), -1);
    for (int i = 0; i < kMaxSounds; ++i) CHECK(f.doc.addSound(clipOf(10, 1)) > 0);
    CHECK_EQ(f.doc.addSound(clipOf(10, 1)), -1);
    f.doc.disableAnimation();
    CHECK(f.doc.sounds().empty());
}
TEST(sound_stays_with_its_frame_when_frames_are_inserted_or_deleted) {
    Film f(5);
    f.doc.addSound(clipOf(100, 1, 3));
    f.doc.addSound(clipOf(100, 1, 0));
    f.doc.gotoFrame(1);
    f.doc.addFrame(false);                    // inserted before the first sound's frame
    CHECK_EQ(f.doc.sounds()[0].startFrame, 4);
    CHECK_EQ(f.doc.sounds()[1].startFrame, 0);
    CHECK(f.doc.removeFrame(2));
    CHECK_EQ(f.doc.sounds()[0].startFrame, 3);
    while (f.doc.frameCount() > 1) f.doc.removeFrame(f.doc.frameCount() - 1);
    CHECK_EQ(f.doc.sounds()[0].startFrame, 0);
}
TEST(sound_is_saved_in_the_project_and_damage_is_refused) {
    Film f(4);
    SoundClip a = clipOf(5000, 1234, 2, 0.75f, "kick");
    auto ramp = std::make_shared<std::vector<int16_t>>(20000);
    for (size_t i = 0; i < ramp->size(); ++i) (*ramp)[i] = int16_t((i * 37) % 4001 - 2000);
    SoundClip b = clipOf(1, 0, 1, 1.f, "ramp");
    b.pcm = ramp;
    const int ida = f.doc.addSound(a), idb = f.doc.addSound(b);
    const QByteArray bytes = serializeProject(f.doc);
    QString err;
    auto back = parseProject(bytes, &err);
    CHECK_MSG(back != nullptr, "%s", err.toUtf8().constData());
    if (!back) return;
    CHECK_EQ(int(back->sounds().size()), 2);
    CHECK_EQ(back->sounds()[0].id, ida);
    CHECK(back->sounds()[0].name == "kick");
    CHECK_EQ(back->sounds()[0].startFrame, 2);
    CHECK_NEAR(back->sounds()[0].volume, 0.75, 0.001);
    CHECK(*back->sounds()[0].pcm == *f.doc.sounds()[0].pcm);
    CHECK(*back->sounds()[1].pcm == *ramp);
    CHECK(back->nextId() > idb);
    // damaged or cut short: refused, never half-loaded
    const int snd = bytes.indexOf("SNDD");
    CHECK(snd > 0);
    QByteArray broken = bytes;
    broken[snd + 20] = char(broken[snd + 20] ^ 0x55);
    CHECK(parseProject(broken, &err) == nullptr);
    CHECK(parseProject(bytes.left(snd + 30), &err) == nullptr);
    QByteArray missing = bytes;                       // an unknown tag is skipped, so the clip has no data
    missing.replace(snd, 4, "XXXX");
    CHECK(parseProject(missing, &err) == nullptr);
    // the thumbnail is still found by hopping over the chunks
    QTemporaryDir dir;
    CHECK(saveProject(f.doc, dir.filePath("s.wpaint")).ok);
    CHECK(!readProjectThumbnail(dir.filePath("s.wpaint")).isNull());
}
TEST(video_frames_replace_an_untouched_frame_and_leave_room_to_draw) {
    Film f;
    CHECK(f.doc.untouched());
    std::vector<Surface> pics;
    for (u32 c : {0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu}) pics.push_back(solid(300, 200, c));
    CHECK_EQ(f.doc.addPictureFrames(std::move(pics), "Video"), 0);
    CHECK_EQ(f.doc.frameCount(), 3);
    CHECK_EQ(f.doc.currentFrame(), 0);
    const auto& layers = f.doc.root();
    CHECK_EQ(int(layers.size()), 3);
    CHECK(layers[0].name == "Paper" && layers[1].name == "Video" && layers[2].name == "Ink");
    CHECK_EQ(f.doc.activeId(), layers[2].id);       // drawing goes over the video
    CHECK_EQ(at(f.doc, 0, 280, 190), 0xFFFF0000u);
    CHECK_EQ(at(f.doc, 2, 5, 5), 0xFF0000FFu);
    // onion skin shows the neighbours' drawings, not their video (which would cover everything)
    f.doc.gotoFrame(1);
    f.doc.active()->pixels.setPixel(7, 7, 0xFF000000u);
    f.doc.gotoFrame(0);
    const QImage onion = f.doc.compositeFrame(1, true);
    CHECK_EQ(reinterpret_cast<const u32*>(onion.constScanLine(7))[7], 0xFF000000u);
    CHECK_EQ(reinterpret_cast<const u32*>(onion.constScanLine(100))[100], 0u);
    QString err;
    auto back = parseProject(serializeProject(f.doc), &err);
    CHECK(back && back->root()[1].noOnion && !back->root()[2].noOnion);
}
TEST(video_frames_go_after_the_current_frame_of_a_drawing_and_undo_in_one_step) {
    Film f(3);
    f.doc.active()->pixels.setPixel(5, 5, 0xFF000000u);
    f.doc.addSound(clipOf(100, 1, 2));
    std::vector<Surface> pics;
    for (int i = 0; i < 4; ++i) pics.push_back(solid(300, 200, 0xFF808080u));
    f.hist.begin();
    CHECK_EQ(f.doc.addPictureFrames(std::move(pics), "Video"), 1);
    CHECK(f.hist.commit("Import video"));
    CHECK_EQ(f.doc.frameCount(), 7);
    CHECK_EQ(f.doc.currentFrame(), 1);
    CHECK_EQ(f.doc.sounds()[0].startFrame, 6);      // moved along with its picture
    CHECK_EQ(at(f.doc, 0, 5, 5), 0xFF000000u);
    CHECK_EQ(at(f.doc, 1, 100, 100), 0xFF808080u);
    CHECK_EQ(at(f.doc, 5, 100, 100), 0xFFFFFFFFu);
    std::vector<uint64_t> dirty; bool all = false;
    CHECK(f.hist.undo(&dirty, &all));
    CHECK_EQ(f.doc.frameCount(), 3);
    CHECK_EQ(f.doc.sounds()[0].startFrame, 2);
    CHECK_EQ(int(f.doc.root().size()), 2);
    // a drawing with no layer above the background gets one to draw on
    Document bare(64, 64, 72);
    bare.addPaintLayer("Video");
    bare.enableAnimation(12);
    std::vector<Surface> one{solid(64, 64, 0xFF123456u)};
    CHECK_EQ(bare.addPictureFrames(std::move(one), "Video"), 0);
    CHECK(bare.root().back().name == "Drawing");
}
TEST(surface_place_matches_blit_across_tiles) {
    QImage img(400, 300, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) img.setPixel(x, y, qRgb(x & 255, y & 255, (x + y) & 255));
    for (const QPoint at : {QPoint(0, 0), QPoint(137, 221), QPoint(-50, -20), QPoint(500, 500)}) {
        Surface a(600, 600, 0), b(600, 600, 0);
        a.blit(img, at.x(), at.y(), true);
        b.place(img, at.x(), at.y());
        CHECK(th::sameSurface(a, b));
    }
}
