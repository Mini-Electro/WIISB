// Ties a StrokeEngine to a document layer: live coverage for display, merge on lift, one undo entry per stroke.
#pragma once
#include "Document.h"
#include "History.h"
#include "StrokeEngine.h"
#include <memory>

namespace wp {
struct StrokeTarget {
    int layerId = -1;
    bool onMask = false;
    u32 rgb = 0;          // straight 0x00RRGGBB
    float opacity = 1.f;
    bool erase = false;
};
class StrokeSession {
public:
    StrokeSession(Document& doc, History& hist, const StrokeParams& params, const StrokeTarget& target);
    void begin(const InputSample& s);
    void add(const InputSample& s);
    // Merge into the layer and record one undo step. Returns the region that changed.
    QRect end();
    // Abandon the stroke and restore the layer (pen lost, Escape...).
    void cancel();
    // Replace the freehand path by a fitted outline (draw-and-hold). Keeps the same session/undo entry.
    // fitted=true: render the clean path with no stabilisation and end the stroke state; false: replay freehand samples.
    QRect replaceWithPath(const std::vector<InputSample>& path, bool fitted);
    QRect takeDirty();
    const LiveStroke* live() const { return m_smudge ? nullptr : &m_live; }
    StrokeEngine& engine() { return *m_engine; }
    bool active() const { return m_active; }
    const StrokeParams& params() const { return m_params; }
    const StrokeTarget& target() const { return m_target; }
    QRect touched() const { return m_touched; }

private:
    void rebuildEngine();
    Document& m_doc;
    History& m_hist;
    StrokeParams m_params;
    StrokeTarget m_target;
    std::unique_ptr<Surface> m_cov;
    std::unique_ptr<StrokeEngine> m_engine;
    LiveStroke m_live;
    bool m_active = false, m_smudge = false;
    QRect m_touched;
};
} // namespace wp
