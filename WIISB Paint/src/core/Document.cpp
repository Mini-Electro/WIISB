#include "Document.h"
#include <QPainter>
#include <algorithm>
#include <execution>
#include <functional>
#include <numeric>

namespace wp {

void applyCoverage(u32* dst, const u32* cov, const LiveStroke& s) {
    const int op = clamp255(int(s.opacity * 255.f + 0.5f));
    const int cr = int((s.rgb >> 16) & 255), cg = int((s.rgb >> 8) & 255), cb = int(s.rgb & 255);
    for (int i = 0; i < kTile * kTile; ++i) {
        const int c = pA(cov[i]);
        if (!c) continue;
        const int a = mul255(c, op);
        if (!a) continue;
        if (s.onMask) {
            int m = pA(dst[i]);
            const bool reveal = !s.erase && luminance(cr, cg, cb) >= 0.5f;
            m = reveal ? m + mul255(255 - m, a) : m - mul255(m, a);
            dst[i] = pack(m, m, m, m);
        } else if (s.erase) {
            if (!s.alphaLock) dst[i] = scale(dst[i], 255 - a);
        } else if (s.alphaLock) {
            const u32 d = dst[i];
            const int da = pA(d);
            if (!da) continue;
            const int ia = 255 - a;
            const int r = mul255(mul255(cr, a), da) + mul255(pR(d), ia);
            const int g = mul255(mul255(cg, a), da) + mul255(pG(d), ia);
            const int b = mul255(mul255(cb, a), da) + mul255(pB(d), ia);
            dst[i] = pack(da, std::min(r, da), std::min(g, da), std::min(b, da));
        } else {
            dst[i] = over(dst[i], pack(a, mul255(cr, a), mul255(cg, a), mul255(cb, a)));
        }
    }
}

namespace {
bool containsId(const Layer& L, int id) {
    if (L.id == id) return true;
    for (auto& c : L.children) if (containsId(c, id)) return true;
    return false;
}

// Render one layer (pixels * mask, or a folder's children) for tile (tx,ty) into buf (premultiplied, NOT opacity-scaled).
bool renderLayer(const Layer& L, int tx, int ty, u32* buf, const LiveStroke* live, int solo, bool forced) {
    if (L.isFolder) {
        std::fill(buf, buf + kTile * kTile, 0u);
        const bool childForced = forced || (solo >= 0 && L.id == solo);
        Document::renderList(L.children, tx, ty, buf, live, solo, childForced);
        if (L.hasMask && L.maskEnabled) {
            const Tile* m = L.mask.tile(tx, ty);
            if (m) for (int i = 0; i < kTile * kTile; ++i) buf[i] = scale(buf[i], pA(m->px[i]));
            else if (pA(L.mask.fill()) != 255) for (int i = 0; i < kTile * kTile; ++i) buf[i] = scale(buf[i], pA(L.mask.fill()));
        }
        return true;
    }
    const Tile* t = L.pixels.tile(tx, ty);
    const bool liveHere = live && live->cov && live->layerId == L.id;
    const Tile* cov = liveHere ? live->cov->tile(tx, ty) : nullptr;
    const bool livePix = liveHere && !live->onMask && cov;
    const bool liveMask = liveHere && live->onMask && cov;
    if (!t && L.pixels.fill() == 0 && !livePix) return false;
    if (t) std::copy(t->px, t->px + kTile * kTile, buf);
    else std::fill(buf, buf + kTile * kTile, L.pixels.fill());
    if (livePix) applyCoverage(buf, cov->px, *live);
    if (L.hasMask && L.maskEnabled) {
        const Tile* m = L.mask.tile(tx, ty);
        if (liveMask) {
            std::vector<u32> tmp(kTile * kTile);
            if (m) std::copy(m->px, m->px + kTile * kTile, tmp.begin());
            else std::fill(tmp.begin(), tmp.end(), L.mask.fill());
            applyCoverage(tmp.data(), cov->px, *live);
            for (int i = 0; i < kTile * kTile; ++i) buf[i] = scale(buf[i], pA(tmp[i]));
        } else if (m) {
            for (int i = 0; i < kTile * kTile; ++i) buf[i] = scale(buf[i], pA(m->px[i]));
        } else if (pA(L.mask.fill()) != 255) {
            for (int i = 0; i < kTile * kTile; ++i) buf[i] = scale(buf[i], pA(L.mask.fill()));
        }
    }
    return true;
}
} // namespace

void Document::renderList(const std::vector<Layer>& list, int tx, int ty, u32* acc, const LiveStroke* live, int solo, bool forced) {
    const int n = int(list.size());
    std::vector<u32> buf(kTile * kTile), tmp(kTile * kTile);
    auto shown = [&](const Layer& L) {
        if (solo >= 0) return forced || L.id == solo || containsId(L, solo);
        return L.visible;
    };
    for (int i = 0; i < n; ++i) {
        const Layer& L = list[i];
        if (L.clip && i > 0) continue; // drawn together with its base
        int j = i + 1;
        while (j < n && list[j].clip) ++j;
        if (!shown(L)) { i = j - 1; continue; }
        if (!renderLayer(L, tx, ty, buf.data(), live, solo, forced)) { i = j - 1; continue; }
        for (int k = i + 1; k < j; ++k) {
            const Layer& C = list[k];
            if (!shown(C)) continue;
            if (!renderLayer(C, tx, ty, tmp.data(), live, solo, forced)) continue;
            const int op = clamp255(int(C.opacity * 255.f + 0.5f));
            for (int p = 0; p < kTile * kTile; ++p) {
                if (!pA(tmp[p])) continue;
                buf[p] = blendClipped(buf[p], scale(tmp[p], op), C.blend);
            }
        }
        const int op = clamp255(int(L.opacity * 255.f + 0.5f));
        if (op == 0) { i = j - 1; continue; }
        if (L.blend == Blend::Normal) {
            for (int p = 0; p < kTile * kTile; ++p) if (pA(buf[p])) acc[p] = over(acc[p], scale(buf[p], op));
        } else {
            for (int p = 0; p < kTile * kTile; ++p) if (pA(buf[p])) acc[p] = blendPixel(acc[p], scale(buf[p], op), L.blend);
        }
        i = j - 1;
    }
}

Document::Document(int w, int h, int dpi) : m_w(w), m_h(h), m_dpi(dpi) {}

Layer* Document::find(int id) {
    std::vector<Layer>* v; int idx; Layer* p;
    return locate(id, v, idx, p) ? &(*v)[idx] : nullptr;
}
const Layer* Document::find(int id) const { return const_cast<Document*>(this)->find(id); }

static bool locateIn(std::vector<Layer>& vec, int id, std::vector<Layer>*& out, int& idx, Layer*& parent, Layer* par) {
    for (int i = 0; i < int(vec.size()); ++i) {
        if (vec[i].id == id) { out = &vec; idx = i; parent = par; return true; }
        if (vec[i].isFolder && locateIn(vec[i].children, id, out, idx, parent, &vec[i])) return true;
    }
    return false;
}
bool Document::locate(int id, std::vector<Layer>*& vec, int& idx, Layer*& parent) {
    return locateIn(m_root, id, vec, idx, parent, nullptr);
}

QString uniqueLayerName(const Document& d, const QString& base) {
    std::vector<QString> names;
    std::function<void(const std::vector<Layer>&)> walk = [&](const std::vector<Layer>& v) {
        for (auto& l : v) { names.push_back(l.name); walk(l.children); }
    };
    walk(d.root());
    auto has = [&](const QString& n) { return std::find(names.begin(), names.end(), n) != names.end(); };
    if (!has(base)) return base;
    for (int i = 2;; ++i) {
        const QString n = QStringLiteral("%1 %2").arg(base).arg(i);
        if (!has(n)) return n;
    }
}

int Document::addPaintLayer(const QString& name, int aboveId, u32 fill) {
    Layer L;
    L.id = m_nextId++;
    L.name = name.isEmpty() ? uniqueLayerName(*this, QStringLiteral("Layer")) : name;
    L.pixels = Surface(m_w, m_h, fill);
    L.mask = Surface(m_w, m_h, 0xFF000000u);
    std::vector<Layer>* v; int idx; Layer* par;
    if (aboveId >= 0 && locate(aboveId, v, idx, par)) v->insert(v->begin() + idx + 1, std::move(L));
    else m_root.push_back(std::move(L));
    return m_nextId - 1;
}
int Document::addFolder(const QString& name, int aboveId) {
    Layer L;
    L.id = m_nextId++;
    L.isFolder = true;
    L.name = name.isEmpty() ? uniqueLayerName(*this, QStringLiteral("Folder")) : name;
    L.mask = Surface(m_w, m_h, 0xFF000000u);
    std::vector<Layer>* v; int idx; Layer* par;
    if (aboveId >= 0 && locate(aboveId, v, idx, par)) v->insert(v->begin() + idx + 1, std::move(L));
    else m_root.push_back(std::move(L));
    return m_nextId - 1;
}
int Document::addClippedLayer(int aboveId) {
    const Layer* base = find(aboveId);
    if (!base) return -1;
    const int id = addPaintLayer(uniqueLayerName(*this, QStringLiteral("Clip")), aboveId);
    find(id)->clip = true;
    return id;
}
int Document::duplicateLayer(int id) {
    std::vector<Layer>* v; int idx; Layer* par;
    if (!locate(id, v, idx, par)) return -1;
    Layer copy = (*v)[idx];
    std::function<void(Layer&)> renumber = [&](Layer& l) { l.id = m_nextId++; for (auto& c : l.children) renumber(c); };
    renumber(copy);
    copy.name = (*v)[idx].name + QStringLiteral(" copy");
    const int nid = copy.id;
    v->insert(v->begin() + idx + 1, std::move(copy));
    return nid;
}
bool Document::removeLayer(int id) {
    std::vector<Layer>* v; int idx; Layer* par;
    if (!locate(id, v, idx, par)) return false;
    // dependents that were clipped to this layer become unclipped
    if (idx + 1 < int(v->size()) && (*v)[idx + 1].clip && !(*v)[idx].clip) (*v)[idx + 1].clip = false;
    v->erase(v->begin() + idx);
    if (m_solo == id) m_solo = -1;
    if (!find(m_active)) {
        const int n = int(v->size());
        m_active = n == 0 ? (m_root.empty() ? -1 : m_root.back().id) : (*v)[std::min(idx, n - 1)].id;
    }
    return true;
}
bool Document::moveLayerStep(int id, int dir) {
    std::vector<Layer>* v; int idx; Layer* par;
    if (!locate(id, v, idx, par)) return false;
    const int ni = idx + dir;
    if (ni < 0 || ni >= int(v->size())) return false;
    std::swap((*v)[idx], (*v)[ni]);
    // keep clip chains sensible: a bottom-most layer cannot be clipped
    if (!(*v)[0].children.empty() || true) (*v)[0].clip = false;
    return true;
}
bool Document::moveLayer(int id, int targetId, bool intoFolder, bool above) {
    if (id == targetId) return false;
    std::vector<Layer>* v; int idx; Layer* par;
    if (!locate(id, v, idx, par)) return false;
    Layer* moving = &(*v)[idx];
    if (containsId(*moving, targetId)) return false; // cannot drop a folder into itself
    Layer taken = std::move(*moving);
    v->erase(v->begin() + idx);
    std::vector<Layer>* tv; int tidx; Layer* tpar;
    if (!locate(targetId, tv, tidx, tpar)) { m_root.push_back(std::move(taken)); return true; }
    if (intoFolder && (*tv)[tidx].isFolder) (*tv)[tidx].children.push_back(std::move(taken));
    else tv->insert(tv->begin() + tidx + (above ? 1 : 0), std::move(taken));
    return true;
}
int Document::mergeDown(int id) {
    std::vector<Layer>* v; int idx; Layer* par;
    if (!locate(id, v, idx, par) || idx == 0) return -1;
    Layer& top = (*v)[idx];
    Layer& low = (*v)[idx - 1];
    if (top.isFolder || low.isFolder) return -1;
    std::vector<Layer> tmp;
    Layer a = low; a.opacity = 1; a.blend = Blend::Normal; a.visible = true; a.clip = false; a.alphaLock = false;
    Layer b = top; b.visible = true;
    tmp.push_back(a);
    tmp.push_back(b);
    Surface out(m_w, m_h, 0);
    const int tx = out.tilesX(), ty = out.tilesY();
    for (int y = 0; y < ty; ++y)
        for (int x = 0; x < tx; ++x) {
            std::vector<u32> acc(kTile * kTile, 0u);
            renderList(tmp, x, y, acc.data(), nullptr, -1, false);
            bool any = false;
            for (u32 p : acc) if (p) { any = true; break; }
            if (any) std::copy(acc.begin(), acc.end(), out.writableTile(x, y)->px);
        }
    low.pixels = std::move(out);
    low.hasMask = false;
    low.mask = Surface(m_w, m_h, 0xFF000000u);
    const int keep = low.id;
    v->erase(v->begin() + idx);
    m_active = keep;
    if (m_solo == id) m_solo = -1;
    return keep;
}
int Document::addMask(int id) {
    Layer* l = find(id);
    if (!l) return -1;
    l->hasMask = true; l->maskEnabled = true;
    l->mask = Surface(m_w, m_h, 0xFF000000u);
    return id;
}
bool Document::removeMask(int id, bool apply) {
    Layer* l = find(id);
    if (!l || !l->hasMask) return false;
    if (apply && !l->isFolder) {
        Surface out(m_w, m_h, 0);
        for (int y = 0; y < out.tilesY(); ++y)
            for (int x = 0; x < out.tilesX(); ++x) {
                std::vector<u32> buf(kTile * kTile);
                if (renderLayer(*l, x, y, buf.data(), nullptr, -1, false)) std::copy(buf.begin(), buf.end(), out.writableTile(x, y)->px);
            }
        l->pixels = std::move(out);
    }
    l->hasMask = false;
    l->mask = Surface(m_w, m_h, 0xFF000000u);
    if (m_editMask) m_editMask = false;
    return true;
}
std::vector<LayerRow> Document::rows() const {
    std::vector<LayerRow> out;
    std::function<void(const std::vector<Layer>&, int, int)> walk = [&](const std::vector<Layer>& v, int depth, int parent) {
        for (int i = int(v.size()) - 1; i >= 0; --i) {
            out.push_back({v[i].id, depth, parent});
            if (v[i].isFolder && v[i].expanded) walk(v[i].children, depth + 1, v[i].id);
        }
    };
    walk(m_root, 0, -1);
    return out;
}
static bool anyAncestor(const std::vector<Layer>& v, int id, bool (*pred)(const Layer&), bool& found) {
    for (auto& l : v) {
        if (l.id == id) { found = true; return pred(l); }
        if (l.isFolder) {
            bool f = false;
            const bool r = anyAncestor(l.children, id, pred, f);
            if (f) { found = true; return r || pred(l); }
        }
    }
    return false;
}
bool Document::isEffectivelyLocked(int id) const {
    bool f = false;
    return anyAncestor(m_root, id, [](const Layer& l) { return l.locked; }, f);
}
bool Document::isEffectivelyVisible(int id) const {
    bool f = false;
    const bool hidden = anyAncestor(m_root, id, [](const Layer& l) { return !l.visible; }, f);
    return !hidden;
}
QString Document::blockReason(int id, bool erase) const {
    const Layer* l = find(id);
    if (!l) return QStringLiteral("No layer selected");
    if (l->isFolder && !m_editMask) return QStringLiteral("Folders hold layers - select a paint layer");
    if (isEffectivelyLocked(id)) return QStringLiteral("\"%1\" is locked").arg(l->name);
    if (!isEffectivelyVisible(id) && m_solo != id) return QStringLiteral("\"%1\" is hidden").arg(l->name);
    if (l->alphaLock && erase && !m_editMask) return QStringLiteral("Alpha lock is on - erasing is blocked");
    return {};
}
float Document::selectionAlpha(int x, int y) const {
    if (!m_selection) return 1.f;
    return pA(m_selection->pixel(x, y)) / 255.f;
}

void Document::compositeTile(int tx, int ty, u32* out, const LiveStroke* live) const {
    std::fill(out, out + kTile * kTile, 0u);
    renderList(m_root, tx, ty, out, live, m_solo, false);
}
namespace {
QImage compositeRoot(const std::vector<Layer>& root, int w, int h, int solo, const LiveStroke* live) {
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(0);
    const int tx = (w + kTile - 1) / kTile, ty = (h + kTile - 1) / kTile;
    std::vector<int> idx(size_t(tx) * ty);
    std::iota(idx.begin(), idx.end(), 0);
    std::for_each(std::execution::par, idx.begin(), idx.end(), [&](int k) {
        const int x = k % tx, y = k / tx;
        std::vector<u32> buf(kTile * kTile, 0u);
        Document::renderList(root, x, y, buf.data(), live, solo, false);
        const int cw = std::min(kTile, w - x * kTile), ch = std::min(kTile, h - y * kTile);
        for (int r = 0; r < ch; ++r)
            std::copy(buf.begin() + r * kTile, buf.begin() + r * kTile + cw, reinterpret_cast<u32*>(img.scanLine(y * kTile + r)) + x * kTile);
    });
    return img;
}
} // namespace
QImage Document::composite(const LiveStroke* live) const {
    QImage img(m_w, m_h, QImage::Format_ARGB32_Premultiplied);
    img.fill(0);
    const int tx = (m_w + kTile - 1) / kTile, ty = (m_h + kTile - 1) / kTile;
    std::vector<int> idx(size_t(tx) * ty);
    std::iota(idx.begin(), idx.end(), 0);
    std::for_each(std::execution::par, idx.begin(), idx.end(), [&](int k) {
        const int x = k % tx, y = k / tx;
        std::vector<u32> buf(kTile * kTile);
        compositeTile(x, y, buf.data(), live);
        const int w = std::min(kTile, m_w - x * kTile), h = std::min(kTile, m_h - y * kTile);
        for (int r = 0; r < h; ++r)
            std::copy(buf.begin() + r * kTile, buf.begin() + r * kTile + w, reinterpret_cast<u32*>(img.scanLine(y * kTile + r)) + x * kTile);
    });
    return img;
}
QImage Document::compositeSource(int source, int layerId) const {
    if (source == 0) return composite();
    std::vector<Layer> list;
    std::function<void(const std::vector<Layer>&)> walk = [&](const std::vector<Layer>& v) {
        for (auto& l : v) {
            if (l.isFolder) { walk(l.children); continue; }
            if (source == 1 && l.id != layerId) continue;
            if (source == 2 && !l.reference) continue;
            Layer c = l; c.visible = true; c.clip = false; c.blend = Blend::Normal; c.opacity = 1.f;
            list.push_back(std::move(c));
        }
    };
    walk(m_root);
    QImage img(m_w, m_h, QImage::Format_ARGB32_Premultiplied);
    img.fill(0);
    const int tx = (m_w + kTile - 1) / kTile, ty = (m_h + kTile - 1) / kTile;
    std::vector<u32> buf(kTile * kTile);
    for (int y = 0; y < ty; ++y)
        for (int x = 0; x < tx; ++x) {
            std::fill(buf.begin(), buf.end(), 0u);
            renderList(list, x, y, buf.data(), nullptr, -1, false);
            const int w = std::min(kTile, m_w - x * kTile), h = std::min(kTile, m_h - y * kTile);
            for (int r = 0; r < h; ++r)
                std::copy(buf.begin() + r * kTile, buf.begin() + r * kTile + w, reinterpret_cast<u32*>(img.scanLine(y * kTile + r)) + x * kTile);
        }
    return img;
}
QImage Document::thumbnail(int maxSide) const {
    QImage full = composite();
    QImage bg(full.size(), QImage::Format_ARGB32_Premultiplied);
    bg.fill(Qt::transparent);
    return full.scaled(maxSide, maxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

DocState Document::captureState() const {
    DocState s;
    s.root = m_root;
    s.frames = m_tl.stored;
    s.curFrame = m_tl.current;
    s.animated = m_tl.enabled;
    s.sounds = m_tl.sounds;
    s.selection = m_selection;
    s.nextId = m_nextId;
    s.activeId = m_active;
    s.editMask = m_editMask;
    return s;
}

namespace {
bool metaEqual(const Layer& a, const Layer& b) {
    if (a.id != b.id || a.name != b.name || a.isFolder != b.isFolder || a.visible != b.visible || a.locked != b.locked ||
        a.alphaLock != b.alphaLock || a.clip != b.clip || a.reference != b.reference || a.expanded != b.expanded ||
        a.carry != b.carry || a.noOnion != b.noOnion || a.opacity != b.opacity || a.blend != b.blend || a.hasMask != b.hasMask || a.maskEnabled != b.maskEnabled ||
        a.children.size() != b.children.size())
        return false;
    for (size_t i = 0; i < a.children.size(); ++i) if (!metaEqual(a.children[i], b.children[i])) return false;
    return true;
}
bool listMetaEqual(const std::vector<Layer>& a, const std::vector<Layer>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) if (!metaEqual(a[i], b[i])) return false;
    return true;
}
void diffSurface(const Surface& a, const Surface& b, std::vector<uint64_t>* keys, size_t* count) {
    for (auto& kv : a.tiles()) {
        auto it = b.tiles().find(kv.first);
        if (it == b.tiles().end() || it->second != kv.second) { if (keys) keys->push_back(kv.first); if (count) ++*count; }
    }
    for (auto& kv : b.tiles())
        if (a.tiles().find(kv.first) == a.tiles().end()) { if (keys) keys->push_back(kv.first); if (count) ++*count; }
}
void diffLists(const std::vector<Layer>& a, const std::vector<Layer>& b, std::vector<uint64_t>* keys, size_t* count) {
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
        diffSurface(a[i].pixels, b[i].pixels, keys, count);
        diffSurface(a[i].mask, b[i].mask, keys, count);
        diffLists(a[i].children, b[i].children, keys, count);
    }
}
} // namespace

namespace {
bool framesSameShape(const DocState& a, const DocState& b) {
    if (a.animated != b.animated || a.curFrame != b.curFrame || a.frames.size() != b.frames.size()) return false;
    for (size_t i = 0; i < a.frames.size(); ++i) if (!listMetaEqual(a.frames[i], b.frames[i])) return false;
    return true;
}
} // namespace
bool Document::sameStructure(const DocState& a, const DocState& b) {
    return listMetaEqual(a.root, b.root) && a.activeId == b.activeId && a.editMask == b.editMask && framesSameShape(a, b) &&
           a.sounds == b.sounds;
}
size_t Document::changedTileCount(const DocState& a, const DocState& b) {
    size_t n = 0;
    if (a.root.size() == b.root.size()) diffLists(a.root, b.root, nullptr, &n);
    else n = 1;
    if (a.selection != b.selection) ++n;
    if (framesSameShape(a, b)) {
        for (size_t i = 0; i < a.frames.size(); ++i) diffLists(a.frames[i], b.frames[i], nullptr, &n);
    } else if (a.animated || b.animated) ++n;
    return n;
}
void Document::restoreState(const DocState& s, std::vector<uint64_t>* dirty, bool* all) {
    const bool sameFrame = m_tl.enabled == s.animated && m_tl.current == s.curFrame;
    bool sameMeta = sameFrame && listMetaEqual(m_root, s.root);
    if (sameMeta && dirty) diffLists(m_root, s.root, dirty, nullptr);
    if (all) *all = !sameMeta;
    m_root = s.root;
    m_tl.enabled = s.animated;
    m_tl.current = s.curFrame;
    m_tl.stored = s.frames;
    m_tl.sounds = s.sounds;
    m_selection = s.selection;
    m_nextId = s.nextId;
    m_active = s.activeId;
    m_editMask = s.editMask;
    if (m_solo >= 0 && !find(m_solo)) m_solo = -1;
}

// ------------------------------------------------------------------ animation
namespace {
// An empty frame with the same layer setup. Layers marked "carry" keep their pixels (paper, backgrounds).
std::vector<Layer> blankCopy(const std::vector<Layer>& src, int w, int h) {
    std::vector<Layer> out;
    out.reserve(src.size());
    for (const Layer& l : src) {
        Layer c = l;
        if (!l.carry) {
            c.pixels = Surface(w, h, 0);
            if (l.hasMask) c.mask = Surface(w, h, 0xFF000000u);
        }
        c.children = blankCopy(l.children, w, h);
        out.push_back(std::move(c));
    }
    return out;
}
} // namespace

void Document::enableAnimation(int fps) {
    if (m_tl.enabled) return;
    m_tl.enabled = true;
    m_tl.fps = std::clamp(fps, kMinFps, kMaxFps);
    m_tl.current = 0;
    m_tl.stored.assign(1, {});
}
void Document::disableAnimation() {
    m_tl.enabled = false;
    m_tl.current = 0;
    m_tl.stored.clear();
    m_tl.sounds.clear();
}
bool Document::gotoFrame(int i) {
    if (!m_tl.enabled || i < 0 || i >= int(m_tl.stored.size())) return false;
    if (i == m_tl.current) return true;
    m_tl.stored[m_tl.current] = std::move(m_root);
    m_root = std::move(m_tl.stored[i]);
    m_tl.stored[i] = {};
    m_tl.current = i;
    if (!find(m_active)) {   // the layer being edited doesn't exist in this frame: pick the topmost paint layer
        m_active = -1;
        for (auto it = m_root.rbegin(); it != m_root.rend() && m_active < 0; ++it) if (!it->isFolder) m_active = it->id;
        if (m_active < 0 && !m_root.empty()) m_active = m_root.back().id;
    }
    if (m_solo >= 0 && !find(m_solo)) m_solo = -1;
    return true;
}
int Document::addFrame(bool duplicateCurrent) {
    if (!m_tl.enabled || int(m_tl.stored.size()) >= kMaxFrames) return -1;
    const int at = m_tl.current + 1;
    m_tl.stored.insert(m_tl.stored.begin() + at, duplicateCurrent ? m_root : blankCopy(m_root, m_w, m_h));
    for (SoundClip& s : m_tl.sounds) if (s.startFrame >= at) ++s.startFrame;
    gotoFrame(at);
    return at;
}
bool Document::removeFrame(int i) {
    if (!m_tl.enabled || m_tl.stored.size() < 2 || i < 0 || i >= int(m_tl.stored.size())) return false;
    if (i == m_tl.current) {
        const int next = i + 1 < int(m_tl.stored.size()) ? i + 1 : i - 1;
        gotoFrame(next);       // parks the doomed frame in stored[i]
    }
    m_tl.stored.erase(m_tl.stored.begin() + i);
    if (m_tl.current > i) --m_tl.current;
    for (SoundClip& s : m_tl.sounds) {
        if (s.startFrame > i) --s.startFrame;
        s.startFrame = std::min(s.startFrame, int(m_tl.stored.size()) - 1);
    }
    return true;
}
namespace {
bool nothingDrawn(const std::vector<Layer>& v) {   // background (carry) layers don't count
    for (const Layer& l : v)
        if (!l.carry && ((!l.isFolder && !l.pixels.isBlank()) || !nothingDrawn(l.children))) return false;
    return true;
}
} // namespace
bool Document::untouched() const { return m_tl.enabled && m_tl.stored.size() == 1 && nothingDrawn(m_root); }

int Document::addPictureFrames(std::vector<Surface> pictures, const QString& layerName) {
    const int n = int(pictures.size());
    if (!m_tl.enabled || n == 0 || int(m_tl.stored.size()) + n > kMaxFrames) return -1;
    const bool replaceBlank = untouched();
    std::vector<Layer> setup = blankCopy(m_root, m_w, m_h);
    auto paintLayer = [&](const QString& name) {
        Layer l;
        l.id = newId();
        l.name = name;
        l.pixels = Surface(m_w, m_h, 0);
        l.mask = Surface(m_w, m_h, 0xFF000000u);
        return l;
    };
    size_t video = 0;
    while (video < setup.size() && !(setup[video].name == layerName && !setup[video].isFolder && !setup[video].carry)) ++video;
    if (video == setup.size()) {
        video = 0;
        while (video < setup.size() && setup[video].carry) ++video;
        setup.insert(setup.begin() + video, paintLayer(layerName));
    }
    setup[video].visible = true;
    setup[video].noOnion = true;
    int drawing = -1;   // somewhere to draw over the pictures
    for (size_t i = video + 1; i < setup.size(); ++i) if (!setup[i].isFolder && !setup[i].carry) drawing = setup[i].id;
    if (drawing < 0) {
        setup.push_back(paintLayer("Drawing"));
        drawing = setup.back().id;
    }

    const int at = m_tl.current + 1;
    std::vector<std::vector<Layer>> added;
    added.reserve(pictures.size());
    for (Surface& picture : pictures) {
        std::vector<Layer> frame = setup;
        frame[video].pixels = std::move(picture);
        added.push_back(std::move(frame));
    }
    m_tl.stored.insert(m_tl.stored.begin() + at, std::make_move_iterator(added.begin()), std::make_move_iterator(added.end()));
    for (SoundClip& s : m_tl.sounds) if (s.startFrame >= at) s.startFrame += n;
    gotoFrame(at);
    if (replaceBlank) removeFrame(at - 1);
    m_active = drawing;
    m_editMask = false;
    m_solo = -1;
    return m_tl.current;
}

int Document::addSound(SoundClip clip) {
    if (!m_tl.enabled || clip.samples() == 0 || clip.samples() > kMaxSoundSamples || int(m_tl.sounds.size()) >= kMaxSounds) return -1;
    size_t total = clip.samples();
    for (const SoundClip& s : m_tl.sounds) total += s.samples();
    if (total > kMaxTotalSoundSamples) return -1;
    clip.id = newId();
    clip.startFrame = std::clamp(clip.startFrame, 0, int(m_tl.stored.size()) - 1);
    clip.volume = std::clamp(clip.volume, 0.f, kMaxSoundVolume);
    m_tl.sounds.push_back(std::move(clip));
    return m_tl.sounds.back().id;
}
bool Document::removeSound(int id) {
    for (auto it = m_tl.sounds.begin(); it != m_tl.sounds.end(); ++it)
        if (it->id == id) { m_tl.sounds.erase(it); return true; }
    return false;
}
bool Document::moveSound(int id, int startFrame) {
    for (SoundClip& s : m_tl.sounds) {
        if (s.id != id) continue;
        const int to = std::clamp(startFrame, 0, int(m_tl.stored.size()) - 1);
        if (to == s.startFrame) return false;
        s.startFrame = to;
        return true;
    }
    return false;
}
bool Document::setSoundVolume(int id, float volume) {
    for (SoundClip& s : m_tl.sounds) {
        if (s.id != id) continue;
        const float v = std::clamp(volume, 0.f, kMaxSoundVolume);
        if (v == s.volume) return false;
        s.volume = v;
        return true;
    }
    return false;
}
bool Document::moveFrame(int from, int to) {
    const int n = int(m_tl.stored.size());
    if (!m_tl.enabled || from < 0 || to < 0 || from >= n || to >= n) return false;
    if (from == to) return true;
    auto v = std::move(m_tl.stored[from]);
    m_tl.stored.erase(m_tl.stored.begin() + from);
    m_tl.stored.insert(m_tl.stored.begin() + to, std::move(v));
    // the current frame is a slot too: keep following the same picture
    if (m_tl.current == from) m_tl.current = to;
    else if (from < m_tl.current && to >= m_tl.current) --m_tl.current;
    else if (from > m_tl.current && to <= m_tl.current) ++m_tl.current;
    return true;
}
const std::vector<Layer>& Document::frameLayers(int i) const {
    return (!m_tl.enabled || i == m_tl.current || i < 0 || i >= int(m_tl.stored.size())) ? m_root : m_tl.stored[i];
}
namespace {
void hideCarry(std::vector<Layer>& v) {
    for (Layer& l : v) { if (l.carry || l.noOnion) l.visible = false; hideCarry(l.children); }
}
} // namespace
QImage Document::compositeFrame(int i, bool skipCarry) const {
    if (i < 0 || i >= frameCount()) { QImage e(m_w, m_h, QImage::Format_ARGB32_Premultiplied); e.fill(0); return e; }
    if (!skipCarry && (!m_tl.enabled || i == m_tl.current)) return composite();
    std::vector<Layer> copy = frameLayers(i);      // tiles are shared, so this copies bookkeeping only
    if (skipCarry) hideCarry(copy);
    return compositeRoot(copy, m_w, m_h, (i == currentFrame()) ? m_solo : -1, nullptr);
}
} // namespace wp
