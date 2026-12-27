#include "ProjectIO.h"
#include <QBuffer>
#include <QFile>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>
#include <execution>

namespace wp {
quint32 crc32(const char* d, qsizetype n) {
    static quint32 table[256];
    static bool init = false;
    if (!init) {
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    quint32 c = 0xFFFFFFFFu;
    for (qsizetype i = 0; i < n; ++i) c = table[(c ^ quint8(d[i])) & 255] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

namespace {
void put32(QByteArray& b, quint32 v) { for (int i = 0; i < 4; ++i) b.append(char((v >> (8 * i)) & 255)); }
void put64(QByteArray& b, quint64 v) { for (int i = 0; i < 8; ++i) b.append(char((v >> (8 * i)) & 255)); }
quint32 get32(const char* p) { quint32 v = 0; for (int i = 0; i < 4; ++i) v |= quint32(quint8(p[i])) << (8 * i); return v; }
quint64 get64(const char* p) { quint64 v = 0; for (int i = 0; i < 8; ++i) v |= quint64(quint8(p[i])) << (8 * i); return v; }
void addChunk(QByteArray& out, const char tag[4], const QByteArray& payload) {
    out.append(tag, 4);
    put32(out, 0);
    put64(out, quint64(payload.size()));
    out.append(payload);
    put32(out, crc32(payload.constData(), payload.size()));
}
QJsonObject layerToJson(const Layer& l) {
    QJsonObject o;
    o["id"] = l.id; o["name"] = l.name; o["folder"] = l.isFolder; o["visible"] = l.visible; o["locked"] = l.locked;
    o["alphaLock"] = l.alphaLock; o["clip"] = l.clip; o["reference"] = l.reference; o["expanded"] = l.expanded; o["carry"] = l.carry;
    if (l.noOnion) o["noOnion"] = true;
    o["opacity"] = double(l.opacity); o["blend"] = int(l.blend); o["hasMask"] = l.hasMask; o["maskEnabled"] = l.maskEnabled;
    QJsonArray ch;
    for (auto& c : l.children) ch.append(layerToJson(c));
    o["children"] = ch;
    return o;
}
void collectPlanes(const Layer& l, std::vector<std::tuple<int, int, const Surface*>>& out) {
    if (!l.isFolder) out.emplace_back(l.id, 0, &l.pixels);
    if (l.hasMask) out.emplace_back(l.id, 1, &l.mask);
    for (auto& c : l.children) collectPlanes(c, out);
}
} // namespace

namespace {
// One pixel plane as a chunk payload. `frame` < 0 writes the version-1 layout (LPLN); otherwise the frame index is prefixed (FPLN).
QByteArray encodePlane(int frame, int id, int plane, const Surface& surf) {
    std::vector<std::pair<uint64_t, const Tile*>> tiles;
    for (auto& kv : surf.tiles()) tiles.emplace_back(kv.first, kv.second.get());
    std::sort(tiles.begin(), tiles.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<QByteArray> comp(tiles.size());
    std::vector<size_t> idx(tiles.size());
    for (size_t i = 0; i < idx.size(); ++i) idx[i] = i;
    std::for_each(std::execution::par, idx.begin(), idx.end(), [&](size_t i) {
        comp[i] = qCompress(reinterpret_cast<const uchar*>(tiles[i].second->px), int(kTileBytes), 3);
    });
    QByteArray payload;
    if (frame >= 0) put32(payload, quint32(frame));
    put32(payload, quint32(id));
    put32(payload, quint32(plane));
    put32(payload, surf.fill());
    put32(payload, quint32(tiles.size()));
    for (size_t i = 0; i < tiles.size(); ++i) {
        put32(payload, quint32(keyX(tiles[i].first)));
        put32(payload, quint32(keyY(tiles[i].first)));
        put32(payload, quint32(comp[i].size()));
        payload.append(comp[i]);
    }
    return payload;
}
void writePlanes(QByteArray& out, int frame, const std::vector<Layer>& root) {
    std::vector<std::tuple<int, int, const Surface*>> planes;
    for (auto& l : root) collectPlanes(l, planes);
    for (auto& [id, plane, surf] : planes) addChunk(out, frame >= 0 ? "FPLN" : "LPLN", encodePlane(frame, id, plane, *surf));
}
QJsonArray layersJson(const std::vector<Layer>& root) {
    QJsonArray a;
    for (auto& l : root) a.append(layerToJson(l));
    return a;
}
} // namespace

QByteArray serializeProject(const Document& doc) {
    const bool anim = doc.animated();
    QByteArray out;
    out.append("WPAINT01", 8);
    put32(out, anim ? 2u : 1u);          // stills stay format 1 so older builds keep opening them
    put32(out, 0);
    QJsonObject meta;
    meta["format"] = "wpaint"; meta["version"] = anim ? 2 : 1; meta["minReader"] = anim ? 2 : 1;
    meta["width"] = doc.width(); meta["height"] = doc.height(); meta["dpi"] = doc.dpi();
    meta["colorSpace"] = doc.colorSpace(); meta["premultiplied"] = true; meta["tileSize"] = kTile;
    meta["nextId"] = doc.nextId(); meta["activeId"] = doc.activeId(); meta["editMask"] = doc.editMask();
    meta["app"] = "WIISB Paint";
    meta["layers"] = layersJson(doc.root());
    addChunk(out, "META", QJsonDocument(meta).toJson(QJsonDocument::Compact));
    writePlanes(out, -1, doc.root());

    if (anim) {
        // META/LPLN hold the current frame (so a reader that ignores animation still shows a picture);
        // ANIM + FPLN hold every other frame.
        const Timeline& tl = doc.timeline();
        QJsonObject a;
        a["fps"] = tl.fps; a["current"] = tl.current; a["loop"] = tl.loop; a["onion"] = tl.onion;
        a["count"] = int(tl.stored.size());
        QJsonArray frames;
        for (size_t i = 0; i < tl.stored.size(); ++i) {
            QJsonObject f;
            if (int(i) != tl.current) f["layers"] = layersJson(tl.stored[i]);
            frames.append(f);
        }
        a["frames"] = frames;
        addChunk(out, "ANIM", QJsonDocument(a).toJson(QJsonDocument::Compact));
        for (size_t i = 0; i < tl.stored.size(); ++i)
            if (int(i) != tl.current) writePlanes(out, int(i), tl.stored[i]);
        if (!tl.sounds.empty()) {
            QJsonArray clips;
            for (const SoundClip& c : tl.sounds) {
                QJsonObject o;
                o["id"] = c.id; o["name"] = c.name; o["start"] = c.startFrame; o["volume"] = double(c.volume);
                o["samples"] = double(c.samples());
                clips.append(o);
            }
            QJsonObject s;
            s["rate"] = kSoundRate; s["channels"] = 2; s["clips"] = clips;
            addChunk(out, "SNDS", QJsonDocument(s).toJson(QJsonDocument::Compact));
            for (size_t i = 0; i < tl.sounds.size(); ++i) {
                QByteArray payload;
                put32(payload, quint32(i));
                payload.append(qCompress(reinterpret_cast<const uchar*>(tl.sounds[i].pcm->data()), qsizetype(tl.sounds[i].samples() * 4), 1));
                addChunk(out, "SNDD", payload);
            }
        }
    }
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    doc.thumbnail(256).save(&buf, "PNG");
    addChunk(out, "THMB", png);
    addChunk(out, "END ", QByteArray());
    return out;
}

namespace {
bool parseLayer(const QJsonObject& o, Layer& l, int w, int h, int depth, int& count, QString* err) {
    if (depth > 32 || ++count > 5000) { *err = "Too many layers or folders nested too deeply"; return false; }
    l.id = o["id"].toInt(-1);
    if (l.id < 0) { *err = "Layer without id"; return false; }
    l.name = o["name"].toString();
    l.isFolder = o["folder"].toBool(); l.visible = o["visible"].toBool(true); l.locked = o["locked"].toBool();
    l.alphaLock = o["alphaLock"].toBool(); l.clip = o["clip"].toBool(); l.reference = o["reference"].toBool();
    l.expanded = o["expanded"].toBool(true);
    l.carry = o["carry"].toBool();
    l.noOnion = o["noOnion"].toBool();
    l.opacity = float(std::clamp(o["opacity"].toDouble(1.0), 0.0, 1.0));
    l.blend = Blend(std::clamp(o["blend"].toInt(0), 0, 4));
    l.hasMask = o["hasMask"].toBool(); l.maskEnabled = o["maskEnabled"].toBool(true);
    l.pixels = Surface(w, h, 0);
    l.mask = Surface(w, h, 0xFF000000u);
    for (auto v : o["children"].toArray()) {
        Layer c;
        if (!parseLayer(v.toObject(), c, w, h, depth + 1, count, err)) return false;
        l.children.push_back(std::move(c));
    }
    return true;
}
Layer* findIn(std::vector<Layer>& v, int id) {
    for (auto& l : v) {
        if (l.id == id) return &l;
        if (Layer* c = findIn(l.children, id)) return c;
    }
    return nullptr;
}
} // namespace

namespace {
// Decodes the tile list of one plane (the part of LPLN/FPLN after the frame index) into `L`.
bool decodePlane(Layer* L, int plane, quint32 fill, quint32 count, const char* pay, qsizetype len, qsizetype q, int w, int h, QString& err) {
    if (!L || plane < 0 || plane > 1) { err = "Layer data refers to a layer that does not exist"; return false; }
    Surface& s = plane == 0 ? L->pixels : L->mask;
    const quint64 maxTiles = quint64(s.tilesX()) * quint64(s.tilesY());
    if (count > maxTiles) { err = "Layer data has more tiles than the canvas can hold"; return false; }
    s = Surface(w, h, fill);
    for (quint32 i = 0; i < count; ++i) {
        if (qsizetype(len) - q < 12) { err = "Layer data is truncated"; return false; }
        const int tx = int(get32(pay + q)), ty = int(get32(pay + q + 4));
        const quint32 clen = get32(pay + q + 8);
        q += 12;
        if (clen < 4 || clen > kTileBytes + 4096 || qsizetype(clen) > qsizetype(len) - q) { err = "Layer tile has an invalid size"; return false; }
        if (tx < 0 || ty < 0 || tx >= s.tilesX() || ty >= s.tilesY()) { err = "Layer tile lies outside the canvas"; return false; }
        const QByteArray comp = QByteArray::fromRawData(pay + q, qsizetype(clen));
        // qCompress prefixes the uncompressed size big-endian: check it before allocating
        const quint32 expect = (quint32(quint8(comp[0])) << 24) | (quint32(quint8(comp[1])) << 16) | (quint32(quint8(comp[2])) << 8) | quint8(comp[3]);
        if (expect != kTileBytes) { err = "Layer tile has an unexpected decoded size"; return false; }
        const QByteArray raw = qUncompress(comp);
        if (raw.size() != qsizetype(kTileBytes)) { err = "Layer tile could not be decoded"; return false; }
        Tile* t = s.writableTile(tx, ty);
        memcpy(t->px, raw.constData(), kTileBytes);
        q += qsizetype(clen);
    }
    return true;
}
} // namespace

std::unique_ptr<Document> parseProject(const QByteArray& data, QString* error) {
    QString dummy;
    QString& err = error ? *error : dummy;
    const char* p = data.constData();
    const qsizetype n = data.size();
    if (n < 16 || memcmp(p, "WPAINT01", 8) != 0) { err = "Not a WIISB Paint project (bad header)"; return nullptr; }
    const quint32 ver = get32(p + 8);
    if (ver > quint32(kProjectVersion)) { err = QString("This project was saved by a newer version (format %1)").arg(ver); return nullptr; }
    qsizetype pos = 16;
    std::unique_ptr<Document> doc;
    bool gotEnd = false, animSeen = false, soundsSeen = false;
    std::vector<SoundClip> sounds;
    std::vector<size_t> soundSamples;   // what each clip's data must decode to
    int w = 0, h = 0;
    while (pos < n) {
        if (n - pos < 16) { err = "Project file is incomplete (truncated chunk header)"; return nullptr; }
        char tag[5] = {p[pos], p[pos + 1], p[pos + 2], p[pos + 3], 0};
        const quint64 len = get64(p + pos + 8);
        pos += 16;
        if (len > quint64(n - pos) || quint64(n - pos) - len < 4) { err = "Project file is incomplete (truncated chunk)"; return nullptr; }
        const char* pay = p + pos;
        const quint32 crc = get32(p + pos + qsizetype(len));
        if (crc32(pay, qsizetype(len)) != crc) { err = QString("Project file is damaged (checksum mismatch in %1)").arg(tag); return nullptr; }
        pos += qsizetype(len) + 4;
        const QByteArray payload = QByteArray::fromRawData(pay, qsizetype(len));
        if (!strcmp(tag, "META")) {
            if (len > (64u << 20)) { err = "Project metadata is implausibly large"; return nullptr; }
            QJsonParseError je;
            const QJsonObject o = QJsonDocument::fromJson(payload, &je).object();
            if (je.error != QJsonParseError::NoError || o["format"].toString() != "wpaint") { err = "Project metadata is unreadable"; return nullptr; }
            if (o["minReader"].toInt(1) > kProjectVersion) { err = "This project needs a newer version of WIISB Paint"; return nullptr; }
            w = o["width"].toInt(); h = o["height"].toInt();
            if (w < 1 || h < 1 || w > kMaxDimension || h > kMaxDimension || qint64(w) * h > kMaxPixels) { err = "Project canvas size is outside supported limits"; return nullptr; }
            doc = std::make_unique<Document>(w, h, std::clamp(o["dpi"].toInt(72), 1, 2400));
            int count = 0;
            for (auto v : o["layers"].toArray()) {
                Layer l;
                if (!parseLayer(v.toObject(), l, w, h, 0, count, &err)) return nullptr;
                doc->root().push_back(std::move(l));
            }
            doc->setNextId(o["nextId"].toInt(1));
            doc->setActive(o["activeId"].toInt(-1));
            doc->setEditMask(o["editMask"].toBool(false));
            // keep ids unique and nextId ahead of all ids
            int maxId = 0;
            std::function<void(const std::vector<Layer>&)> walk = [&](const std::vector<Layer>& v) { for (auto& l : v) { maxId = std::max(maxId, l.id); walk(l.children); } };
            walk(doc->root());
            if (doc->nextId() <= maxId) doc->setNextId(maxId + 1);
        } else if (!strcmp(tag, "LPLN")) {
            if (!doc) { err = "Project layer data appears before metadata"; return nullptr; }
            if (len < 16) { err = "Layer data chunk is too short"; return nullptr; }
            if (!decodePlane(findIn(doc->root(), int(get32(pay))), int(get32(pay + 4)), get32(pay + 8), get32(pay + 12), pay, qsizetype(len), 16, w, h, err)) return nullptr;
        } else if (!strcmp(tag, "ANIM")) {
            if (!doc) { err = "Animation data appears before metadata"; return nullptr; }
            if (len > (64u << 20)) { err = "Animation metadata is implausibly large"; return nullptr; }
            if (animSeen) { err = "Project contains two animation blocks"; return nullptr; }
            QJsonParseError je;
            const QJsonObject o = QJsonDocument::fromJson(payload, &je).object();
            const QJsonArray frames = o["frames"].toArray();
            const int cur = o["current"].toInt(-1);
            if (je.error != QJsonParseError::NoError || frames.isEmpty() || frames.size() > kMaxFrames || o["count"].toInt() != frames.size() || cur < 0 || cur >= frames.size()) {
                err = "Animation metadata is unreadable"; return nullptr;
            }
            Timeline tl;
            tl.enabled = true;
            tl.fps = std::clamp(o["fps"].toInt(12), kMinFps, kMaxFps);
            tl.current = cur;
            tl.loop = o["loop"].toBool(true);
            tl.onion = o["onion"].toBool(false);
            tl.stored.resize(size_t(frames.size()));
            int total = 0;
            for (int i = 0; i < frames.size(); ++i) {
                if (i == cur) continue;
                int count = 0;
                for (auto v : frames[i].toObject()["layers"].toArray()) {
                    Layer l;
                    if (!parseLayer(v.toObject(), l, w, h, 0, count, &err)) return nullptr;
                    tl.stored[size_t(i)].push_back(std::move(l));
                }
                total += count;
                if (total > 100000) { err = "Animation has too many layers in total"; return nullptr; }
            }
            doc->setTimeline(std::move(tl));
            animSeen = true;
        } else if (!strcmp(tag, "FPLN")) {
            if (!doc || !animSeen) { err = "Frame data appears before the animation metadata"; return nullptr; }
            if (len < 20) { err = "Frame data chunk is too short"; return nullptr; }
            const quint32 frame = get32(pay);
            Timeline& tl = doc->timelineRef();
            if (frame >= tl.stored.size() || int(frame) == tl.current) { err = "Frame data refers to a frame that does not exist"; return nullptr; }
            if (!decodePlane(findIn(tl.stored[frame], int(get32(pay + 4))), int(get32(pay + 8)), get32(pay + 12), get32(pay + 16), pay, qsizetype(len), 20, w, h, err)) return nullptr;
        } else if (!strcmp(tag, "SNDS")) {
            if (!animSeen || soundsSeen) { err = "Sound information is out of place"; return nullptr; }
            if (len > (1u << 20)) { err = "Sound information is implausibly large"; return nullptr; }
            QJsonParseError je;
            const QJsonObject o = QJsonDocument::fromJson(payload, &je).object();
            const QJsonArray clips = o["clips"].toArray();
            if (je.error != QJsonParseError::NoError || o["rate"].toInt() != kSoundRate || o["channels"].toInt() != 2 || clips.size() > kMaxSounds) {
                err = "Sound information is unreadable"; return nullptr;
            }
            size_t total = 0;
            for (auto v : clips) {
                const QJsonObject c = v.toObject();
                const double samples = c["samples"].toDouble();
                if (!(samples >= 1 && samples <= double(kMaxSoundSamples))) { err = "A sound has an impossible length"; return nullptr; }
                total += size_t(samples);
                if (total > kMaxTotalSoundSamples) { err = "The project holds more sound than is supported"; return nullptr; }
                SoundClip clip;
                clip.id = c["id"].toInt(0);
                clip.name = c["name"].toString().left(200);
                clip.startFrame = std::clamp(c["start"].toInt(0), 0, int(doc->timeline().stored.size()) - 1);
                clip.volume = float(std::clamp(c["volume"].toDouble(1.0), 0.0, double(kMaxSoundVolume)));
                sounds.push_back(clip);
                soundSamples.push_back(size_t(samples));
            }
            soundsSeen = true;
        } else if (!strcmp(tag, "SNDD")) {
            if (!soundsSeen || len < 8) { err = "Sound data is out of place"; return nullptr; }
            const quint32 i = get32(pay);
            if (i >= sounds.size() || sounds[i].pcm) { err = "Sound data refers to a sound that does not exist"; return nullptr; }
            const size_t bytes = soundSamples[i] * 4;
            const uchar* z = reinterpret_cast<const uchar*>(pay + 4);
            const size_t expect = (size_t(z[0]) << 24) | (size_t(z[1]) << 16) | (size_t(z[2]) << 8) | size_t(z[3]);
            if (expect != bytes) { err = "Sound data has an unexpected length"; return nullptr; }
            const QByteArray raw = qUncompress(QByteArray::fromRawData(pay + 4, qsizetype(len) - 4));
            if (raw.size() != qsizetype(bytes)) { err = "Sound data could not be decoded"; return nullptr; }
            auto pcm = std::make_shared<std::vector<int16_t>>(soundSamples[i] * 2);
            memcpy(pcm->data(), raw.constData(), bytes);
            sounds[i].pcm = std::move(pcm);
        } else if (!strcmp(tag, "END ")) {
            gotEnd = true;
        }
        // unknown chunks (e.g. THMB, future extensions) are skipped
    }
    if (!doc) { err = "Project has no metadata"; return nullptr; }
    if (!gotEnd) { err = "Project file is incomplete (missing end marker)"; return nullptr; }
    if (ver >= 2 && !animSeen) { err = "Project file is incomplete (animation data is missing)"; return nullptr; }
    for (const SoundClip& c : sounds)
        if (!c.pcm) { err = "Project file is incomplete (sound data is missing)"; return nullptr; }
    if (doc->animated()) {   // ids in the other frames must not be handed out again
        doc->timelineRef().sounds = std::move(sounds);
        int maxId = doc->nextId() - 1;
        for (const SoundClip& c : doc->sounds()) maxId = std::max(maxId, c.id);
        std::function<void(const std::vector<Layer>&)> walk = [&](const std::vector<Layer>& v) { for (auto& l : v) { maxId = std::max(maxId, l.id); walk(l.children); } };
        for (auto& f : doc->timeline().stored) walk(f);
        if (doc->nextId() <= maxId) doc->setNextId(maxId + 1);
    }
    if (!doc->find(doc->activeId())) { doc->setActive(doc->root().empty() ? -1 : doc->root().back().id); }
    return doc;
}

IOResult saveBytesAtomic(const QByteArray& data, const QString& path, const SaveOptions& opt) {
    QSaveFile f(path);
    f.setDirectWriteFallback(false);
    if (!f.open(QIODevice::WriteOnly)) return IOResult::fail("Cannot write " + path + ": " + f.errorString());
    if (opt.failAfterBytes >= 0 && opt.failAfterBytes < data.size()) {
        f.write(data.constData(), opt.failAfterBytes);
        f.cancelWriting();
        return IOResult::fail("Simulated write failure");
    }
    if (f.write(data) != data.size()) { f.cancelWriting(); return IOResult::fail("Write failed: " + f.errorString()); }
    if (!f.commit()) return IOResult::fail("Could not finish writing " + path + ": " + f.errorString());
    return IOResult::success();
}
IOResult saveProject(const Document& doc, const QString& path, const SaveOptions& opt) {
    return saveBytesAtomic(serializeProject(doc), path, opt);
}
std::unique_ptr<Document> loadProject(const QString& path, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { if (error) *error = "Cannot open " + path + ": " + f.errorString(); return nullptr; }
    if (f.size() > (qint64(8) << 30)) { if (error) *error = "File is too large to be a project"; return nullptr; }
    return parseProject(f.readAll(), error);
}
QImage readProjectThumbnail(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || !f.seek(16)) return {};
    // hop from chunk to chunk: a project made from a video can be hundreds of megabytes
    while (f.pos() + 16 <= f.size()) {
        const QByteArray head = f.read(16);
        if (head.size() != 16) break;
        const quint64 len = get64(head.constData() + 8);
        if (len > quint64(f.size() - f.pos())) break;
        if (!memcmp(head.constData(), "THMB", 4)) {
            QImage img;
            img.loadFromData(f.read(qint64(len)), "PNG");
            return img;
        }
        if (!f.seek(f.pos() + qint64(len) + 4)) break;
    }
    return {};
}

QImage compositeStraight(const Document& doc) {
    QImage img = doc.composite();
    QImage out = img.convertToFormat(QImage::Format_ARGB32);
    const int dpm = int(doc.dpi() / 0.0254 + 0.5);
    out.setDotsPerMeterX(dpm);
    out.setDotsPerMeterY(dpm);
    return out;
}
QImage flattenOver(const Document& doc, const QColor& matte) {
    QImage img = doc.composite();
    QImage out(img.size(), QImage::Format_ARGB32_Premultiplied);
    out.fill(matte);
    for (int y = 0; y < img.height(); ++y) {
        const u32* s = reinterpret_cast<const u32*>(img.constScanLine(y));
        u32* d = reinterpret_cast<u32*>(out.scanLine(y));
        for (int x = 0; x < img.width(); ++x) d[x] = over(d[x], s[x]);
    }
    QImage rgb = out.convertToFormat(QImage::Format_RGB32);
    const int dpm = int(doc.dpi() / 0.0254 + 0.5);
    rgb.setDotsPerMeterX(dpm);
    rgb.setDotsPerMeterY(dpm);
    return rgb;
}
static IOResult saveImageAtomic(const QImage& img, const QString& path, const char* fmt, int quality) {
    QSaveFile f(path);
    f.setDirectWriteFallback(false);
    if (!f.open(QIODevice::WriteOnly)) return IOResult::fail("Cannot write " + path + ": " + f.errorString());
    QImageWriter w(&f, fmt);
    if (quality >= 0) w.setQuality(quality);
    if (!w.write(img)) { f.cancelWriting(); return IOResult::fail("Could not encode image: " + w.errorString()); }
    if (!f.commit()) return IOResult::fail("Could not finish writing " + path);
    return IOResult::success();
}
IOResult exportPng(const Document& doc, const QString& path) { return saveImageAtomic(compositeStraight(doc), path, "PNG", -1); }
IOResult exportJpeg(const Document& doc, const QString& path, const QColor& matte, int quality) {
    return saveImageAtomic(flattenOver(doc, matte), path, "JPEG", std::clamp(quality, 1, 100));
}
QImage previewJpeg(const Document& doc, const QColor& matte, int quality) {
    QImage src = flattenOver(doc, matte);
    QByteArray ba;
    QBuffer b(&ba);
    b.open(QIODevice::WriteOnly);
    QImageWriter w(&b, "JPEG");
    w.setQuality(std::clamp(quality, 1, 100));
    w.write(src);
    QImage out;
    out.loadFromData(ba, "JPEG");
    return out;
}
std::unique_ptr<Document> importImage(const QString& path, QString* error) {
    QImageReader r(path);
    r.setAutoTransform(true);
    const QSize sz = r.size();
    if (sz.isValid() && (sz.width() > kMaxDimension || sz.height() > kMaxDimension || qint64(sz.width()) * sz.height() > kMaxPixels)) {
        if (error) *error = "Image is larger than the supported canvas size";
        return nullptr;
    }
    QImage img = r.read();
    if (img.isNull()) { if (error) *error = "Cannot read image: " + r.errorString(); return nullptr; }
    int dpi = img.dotsPerMeterX() > 0 ? int(img.dotsPerMeterX() * 0.0254 + 0.5) : 72;
    auto doc = std::make_unique<Document>(img.width(), img.height(), std::clamp(dpi, 1, 2400));
    const int id = doc->addPaintLayer("Image");
    doc->find(id)->pixels.blit(img, 0, 0, true);
    doc->setActive(id);
    return doc;
}
} // namespace wp
