#include "core/AnimExport.h"
#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace wp {
std::vector<int> gifDelays(int frames, int fps) {
    fps = std::clamp(fps, kMinFps, kMaxFps);
    std::vector<int> d;
    d.reserve(size_t(std::max(0, frames)));
    const double each = 100.0 / fps;
    for (int i = 0; i < frames; ++i) {
        const int v = int(std::llround((i + 1) * each)) - int(std::llround(i * each));
        d.push_back(std::max(2, v));
    }
    return d;
}

namespace {
struct Rgb { uint8_t r, g, b; };

// ---- palette: median cut over a 15-bit colour histogram ----
struct Bin { int key; uint32_t n; uint64_t sr, sg, sb; };
struct Box { std::vector<int> bins; uint64_t pop = 0; };

int chan(int key, int c) { return (key >> (10 - 5 * c)) & 31; }   // c: 0 = r, 1 = g, 2 = b

// Splits the box with the widest colour spread at the population median until `want` boxes exist.
std::vector<Box> medianCut(std::vector<Bin>& bins, int want) {
    std::vector<Box> boxes(1);
    for (int i = 0; i < int(bins.size()); ++i) { boxes[0].bins.push_back(i); boxes[0].pop += bins[size_t(i)].n; }
    auto spread = [&](const Box& b, int& widest) {
        int lo[3] = {31, 31, 31}, hi[3] = {0, 0, 0};
        for (int i : b.bins)
            for (int c = 0; c < 3; ++c) { const int v = chan(bins[size_t(i)].key, c); lo[c] = std::min(lo[c], v); hi[c] = std::max(hi[c], v); }
        int best = 0; widest = 0;
        for (int c = 0; c < 3; ++c) if (hi[c] - lo[c] > best) { best = hi[c] - lo[c]; widest = c; }
        return best;
    };
    while (int(boxes.size()) < want) {
        int pick = -1, pickW = 0;
        double bestScore = 0;
        for (int i = 0; i < int(boxes.size()); ++i) {
            if (boxes[size_t(i)].bins.size() < 2) continue;
            int w = 0;
            const int sp = spread(boxes[size_t(i)], w);
            if (sp == 0) continue;
            const double score = double(sp) * std::sqrt(double(boxes[size_t(i)].pop));
            if (score > bestScore) { bestScore = score; pick = i; pickW = w; }
        }
        if (pick < 0) break;
        Box& b = boxes[size_t(pick)];
        std::sort(b.bins.begin(), b.bins.end(), [&](int x, int y) { return chan(bins[size_t(x)].key, pickW) < chan(bins[size_t(y)].key, pickW); });
        uint64_t acc = 0, half = b.pop / 2;
        size_t cut = 1;
        for (size_t i = 0; i < b.bins.size(); ++i) { acc += bins[size_t(b.bins[i])].n; if (acc >= half) { cut = i + 1; break; } }
        cut = std::clamp<size_t>(cut, 1, b.bins.size() - 1);
        Box hiBox;
        hiBox.bins.assign(b.bins.begin() + long(cut), b.bins.end());
        b.bins.resize(cut);
        b.pop = 0; for (int i : b.bins) b.pop += bins[size_t(i)].n;
        for (int i : hiBox.bins) hiBox.pop += bins[size_t(i)].n;
        boxes.push_back(std::move(hiBox));
    }
    return boxes;
}

// ---- LZW (variable code size, the same procedure giflib uses) ----
class BitSink {
public:
    void put(uint32_t code, int bits) {
        m_acc |= uint64_t(code) << m_n;
        m_n += bits;
        while (m_n >= 8) { m_out.push_back(uint8_t(m_acc & 255)); m_acc >>= 8; m_n -= 8; }
    }
    void flush() { if (m_n > 0) { m_out.push_back(uint8_t(m_acc & 255)); m_acc = 0; m_n = 0; } }
    std::vector<uint8_t>& bytes() { return m_out; }
private:
    std::vector<uint8_t> m_out;
    uint64_t m_acc = 0;
    int m_n = 0;
};

std::vector<uint8_t> lzwEncode(const std::vector<uint8_t>& px) {
    constexpr int kClear = 256, kEoi = 257, kHash = 16411;
    BitSink sink;
    int running = kEoi + 1, bits = 9, maxCode1 = 1 << bits;
    std::vector<uint32_t> keys(kHash, 0xFFFFFFFFu);
    std::vector<uint16_t> vals(kHash, 0);
    auto outCode = [&](int code) {
        sink.put(uint32_t(code), bits);
        if (running >= maxCode1 && code <= 4095) maxCode1 = 1 << ++bits;
    };
    auto resetTable = [&] { std::fill(keys.begin(), keys.end(), 0xFFFFFFFFu); running = kEoi + 1; bits = 9; maxCode1 = 1 << bits; };
    outCode(kClear);
    if (px.empty()) { outCode(kEoi); sink.flush(); return std::move(sink.bytes()); }
    int cur = px[0];
    for (size_t i = 1; i < px.size(); ++i) {
        const int c = px[i];
        const uint32_t key = (uint32_t(cur) << 8) | uint32_t(c);
        uint32_t h = (key * 2654435761u) % kHash;
        bool found = false;
        while (keys[h] != 0xFFFFFFFFu) {
            if (keys[h] == key) { cur = vals[h]; found = true; break; }
            h = (h + 1) % kHash;
        }
        if (found) continue;
        outCode(cur);
        cur = c;
        if (running >= 4095) {
            outCode(kClear);
            resetTable();
        } else {
            keys[h] = key;       // h is the empty slot the probe stopped at
            vals[h] = uint16_t(running++);
        }
    }
    outCode(cur);
    outCode(kEoi);
    sink.flush();
    return std::move(sink.bytes());
}

void put16(QByteArray& o, int v) { o.append(char(v & 255)); o.append(char((v >> 8) & 255)); }
} // namespace

QByteArray encodeGif(const std::vector<QImage>& frames, const GifOptions& opt, QString* error) {
    auto fail = [&](const QString& m) { if (error) *error = m; return QByteArray(); };
    if (frames.empty()) return fail("There are no frames to export.");
    const QSize sz = frames[0].size();
    if (sz.width() < 1 || sz.height() < 1 || sz.width() > 65535 || sz.height() > 65535) return fail("The picture size can't be stored in a GIF.");
    const bool hasMatte = opt.matte.isValid();

    // straight-alpha copies; with a matte every pixel becomes opaque
    std::vector<QImage> src;
    src.reserve(frames.size());
    bool anyTransparent = false;
    for (const QImage& f : frames) {
        if (f.size() != sz) return fail("The frames are not all the same size.");
        QImage s = f.convertToFormat(QImage::Format_ARGB32);
        if (hasMatte) {
            const int mr = opt.matte.red(), mg = opt.matte.green(), mb = opt.matte.blue();
            for (int y = 0; y < s.height(); ++y) {
                QRgb* line = reinterpret_cast<QRgb*>(s.scanLine(y));
                for (int x = 0; x < s.width(); ++x) {
                    const int a = qAlpha(line[x]);
                    line[x] = qRgb((qRed(line[x]) * a + mr * (255 - a) + 127) / 255, (qGreen(line[x]) * a + mg * (255 - a) + 127) / 255, (qBlue(line[x]) * a + mb * (255 - a) + 127) / 255);
                }
            }
        } else {
            for (int y = 0; y < s.height() && !anyTransparent; ++y) {
                const QRgb* line = reinterpret_cast<const QRgb*>(s.constScanLine(y));
                for (int x = 0; x < s.width(); ++x) if (qAlpha(line[x]) < 128) { anyTransparent = true; break; }
            }
        }
        src.push_back(std::move(s));
    }

    // histogram of every opaque pixel in every frame
    std::vector<Bin> table(32768);
    for (int i = 0; i < 32768; ++i) table[size_t(i)] = {i, 0, 0, 0, 0};
    for (const QImage& s : src)
        for (int y = 0; y < s.height(); ++y) {
            const QRgb* line = reinterpret_cast<const QRgb*>(s.constScanLine(y));
            for (int x = 0; x < s.width(); ++x) {
                if (qAlpha(line[x]) < 128) continue;
                const int r = qRed(line[x]), g = qGreen(line[x]), b = qBlue(line[x]);
                Bin& bn = table[size_t(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3))];
                ++bn.n; bn.sr += uint64_t(r); bn.sg += uint64_t(g); bn.sb += uint64_t(b);
            }
        }
    std::vector<Bin> bins;
    for (const Bin& b : table) if (b.n) bins.push_back(b);
    const int want = anyTransparent ? 255 : 256;
    std::vector<Box> boxes = bins.empty() ? std::vector<Box>() : medianCut(bins, want);
    std::array<Rgb, 256> pal{};
    std::vector<int16_t> lut(32768, 0);
    for (size_t bi = 0; bi < boxes.size(); ++bi) {
        uint64_t n = 0, r = 0, g = 0, b = 0;
        for (int i : boxes[bi].bins) { const Bin& bn = bins[size_t(i)]; n += bn.n; r += bn.sr; g += bn.sg; b += bn.sb; lut[size_t(bn.key)] = int16_t(bi); }
        if (n) pal[bi] = {uint8_t((r + n / 2) / n), uint8_t((g + n / 2) / n), uint8_t((b + n / 2) / n)};
    }
    const int transparentIndex = anyTransparent ? int(std::min<size_t>(boxes.size(), 255)) : -1;

    QByteArray out;
    out.append("GIF89a", 6);
    put16(out, sz.width());
    put16(out, sz.height());
    out.append(char(0xF7));      // global colour table, 8 bits of colour, 256 entries
    out.append(char(0));         // background index
    out.append(char(0));         // pixel aspect ratio
    for (const Rgb& c : pal) { out.append(char(c.r)); out.append(char(c.g)); out.append(char(c.b)); }
    if (opt.loop) {
        out.append("\x21\xFF\x0B" "NETSCAPE2.0" "\x03\x01\x00\x00\x00", 3 + 11 + 5);   // loop forever
    }
    const std::vector<int> delays = gifDelays(int(src.size()), opt.fps);
    std::vector<uint8_t> idx(size_t(sz.width()) * size_t(sz.height()));
    for (size_t f = 0; f < src.size(); ++f) {
        const QImage& s = src[f];
        for (int y = 0; y < sz.height(); ++y) {
            const QRgb* line = reinterpret_cast<const QRgb*>(s.constScanLine(y));
            uint8_t* o = idx.data() + size_t(y) * size_t(sz.width());
            for (int x = 0; x < sz.width(); ++x) {
                if (qAlpha(line[x]) < 128) { o[x] = uint8_t(transparentIndex < 0 ? 0 : transparentIndex); continue; }
                o[x] = uint8_t(lut[size_t(((qRed(line[x]) >> 3) << 10) | ((qGreen(line[x]) >> 3) << 5) | (qBlue(line[x]) >> 3))]);
            }
        }
        // graphic control extension: disposal 2 (clear to background) when there is transparency, so frames don't pile up
        out.append("\x21\xF9\x04", 3);
        out.append(char((anyTransparent ? (2 << 2) : (1 << 2)) | (anyTransparent ? 1 : 0)));
        put16(out, delays[f]);
        out.append(char(anyTransparent ? transparentIndex : 0));
        out.append(char(0));
        out.append(char(0x2C));
        put16(out, 0); put16(out, 0); put16(out, sz.width()); put16(out, sz.height());
        out.append(char(0));     // no local colour table, not interlaced
        out.append(char(8));     // LZW minimum code size
        const std::vector<uint8_t> data = lzwEncode(idx);
        for (size_t pos = 0; pos < data.size(); pos += 255) {
            const size_t n = std::min<size_t>(255, data.size() - pos);
            out.append(char(n));
            out.append(reinterpret_cast<const char*>(data.data() + pos), qsizetype(n));
        }
        out.append(char(0));
    }
    out.append(char(0x3B));
    return out;
}

IOResult exportGif(const Document& doc, const QString& path, const GifOptions& opt) {
    std::vector<QImage> frames;
    const int n = doc.frameCount();
    frames.reserve(size_t(n));
    for (int i = 0; i < n; ++i) frames.push_back(doc.compositeFrame(i));
    QString err;
    GifOptions o = opt;
    o.fps = doc.fps();
    const QByteArray bytes = encodeGif(frames, o, &err);
    if (bytes.isEmpty()) return IOResult::fail(err);
    return saveBytesAtomic(bytes, path);
}

IOResult exportPngSequence(const Document& doc, const QString& folder, const QString& base, QStringList* written) {
    if (!QDir().mkpath(folder)) return IOResult::fail("Could not create the folder " + QDir::toNativeSeparators(folder));
    const int n = doc.frameCount();
    for (int i = 0; i < n; ++i) {
        const QString path = QDir(folder).filePath(QString("%1_%2.png").arg(base).arg(i + 1, 4, 10, QChar('0')));
        const QImage img = doc.compositeFrame(i).convertToFormat(QImage::Format_ARGB32);
        QByteArray bytes;
        QBuffer buf(&bytes);
        buf.open(QIODevice::WriteOnly);
        if (!img.save(&buf, "PNG")) return IOResult::fail("Could not encode frame " + QString::number(i + 1));
        const IOResult r = saveBytesAtomic(bytes, path);
        if (!r.ok) return r;
        if (written) written->append(path);
    }
    return IOResult::success();
}
} // namespace wp
