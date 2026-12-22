#include "StrokeSession.h"

namespace wp {
StrokeSession::StrokeSession(Document& doc, History& hist, const StrokeParams& params, const StrokeTarget& target)
    : m_doc(doc), m_hist(hist), m_params(params), m_target(target) {
    m_smudge = params.brush.kind == BrushKind::Smudge;
    m_cov = std::make_unique<Surface>(doc.width(), doc.height(), 0);
    m_live.layerId = target.layerId;
    m_live.onMask = target.onMask;
    m_live.cov = m_cov.get();
    m_live.rgb = target.rgb;
    m_live.opacity = target.opacity;
    m_live.erase = target.erase;
    const Layer* l = doc.find(target.layerId);
    m_live.alphaLock = l && l->alphaLock && !target.onMask;
    rebuildEngine();
}
void StrokeSession::rebuildEngine() {
    Layer* l = m_doc.find(m_target.layerId);
    Surface* smudgeTarget = (m_smudge && l) ? (m_target.onMask ? &l->mask : &l->pixels) : nullptr;
    m_engine = std::make_unique<StrokeEngine>(m_params, m_smudge ? nullptr : m_cov.get(), smudgeTarget, m_doc.selection().get(), m_doc.rect());
}
void StrokeSession::begin(const InputSample& s) {
    m_hist.begin();
    m_active = true;
    m_engine->begin(s);
}
void StrokeSession::add(const InputSample& s) {
    if (m_active) m_engine->add(s);
}
QRect StrokeSession::takeDirty() {
    const QRect r = m_engine->takeDirty();
    m_touched = m_touched.united(r);
    return r;
}
QRect StrokeSession::end() {
    if (!m_active) return {};
    m_engine->end();
    QRect dirty = m_engine->takeDirty();
    m_touched = m_touched.united(dirty);
    Layer* l = m_doc.find(m_target.layerId);
    if (l && !m_smudge) {
        Surface& plane = m_target.onMask ? l->mask : l->pixels;
        for (auto& kv : m_cov->tiles()) {
            Tile* t = plane.writableTile(keyX(kv.first), keyY(kv.first));
            applyCoverage(t->px, kv.second->px, m_live);
        }
        m_live.cov = nullptr;
    }
    m_active = false;
    m_hist.commit(m_target.erase ? "Erase" : (m_smudge ? "Blend" : "Brush stroke"));
    return m_touched.united(dirty);
}
void StrokeSession::cancel() {
    if (!m_active) return;
    m_active = false;
    const QRect r = m_touched.united(m_engine->strokeBounds());
    m_hist.cancel();
    m_touched = r;
}
QRect StrokeSession::replaceWithPath(const std::vector<InputSample>& path, bool fitted) {
    if (!m_active || m_smudge || path.size() < 2) return {};
    const QRect old = m_touched.united(m_engine->strokeBounds());
    m_cov->clearAll(0);
    StrokeParams p = m_params;
    if (fitted) p.stabilisation = 0;      // the fitted path is already clean
    m_engine = std::make_unique<StrokeEngine>(p, m_cov.get(), nullptr, m_doc.selection().get(), m_doc.rect());
    m_engine->begin(path.front());
    for (size_t i = 1; i < path.size(); ++i) m_engine->add(path[i]);
    if (fitted) m_engine->end();          // a fitted shape is complete (exact end taper, no catch-up needed)
    m_touched = old.united(m_engine->strokeBounds());
    m_engine->takeDirty();
    return m_touched;
}
} // namespace wp
