// Document model: layer tree, selection, compositor. No GUI/widget dependencies.
#pragma once
#include "Sound.h"
#include "Surface.h"
#include <QString>
#include <memory>
#include <algorithm>
#include <vector>

namespace wp {
struct Layer {
    int id = 0;
    QString name;
    bool isFolder = false;
    bool visible = true;
    bool locked = false;
    bool alphaLock = false;
    bool clip = false;       // clipped to the layer below it (its alpha is the clipping base)
    bool reference = false;  // marked as a fill/boundary reference layer
    bool carry = false;      // animation: this layer's pixels are copied into every new blank frame (backgrounds, paper)
    bool noOnion = false;    // animation: never shown as onion skin (imported video, which would cover the whole canvas)
    bool expanded = true;    // folders
    float opacity = 1.f;
    Blend blend = Blend::Normal;
    bool hasMask = false;
    bool maskEnabled = true;
    Surface pixels;          // paint data (unused for folders)
    Surface mask;            // grey mask in the alpha channel; missing tile = fully revealed
    std::vector<Layer> children; // bottom -> top
};

// Immutable-ish snapshot of everything undo needs (tiles are shared copy-on-write).
struct DocState {
    std::vector<Layer> root;
    // animation: the other frames (the slot of the current frame is empty because its layers are `root`)
    std::vector<std::vector<Layer>> frames;
    int curFrame = 0;
    bool animated = false;
    std::vector<SoundClip> sounds;
    std::shared_ptr<const Surface> selection;
    int nextId = 1;
    int activeId = -1;
    bool editMask = false;
};

// A stroke in progress: coverage accumulated in `cov`, merged into the target plane at display and commit time.
struct LiveStroke {
    int layerId = -1;
    bool onMask = false;
    const Surface* cov = nullptr;
    u32 rgb = 0;          // 0x00RRGGBB straight colour
    float opacity = 1.f;
    bool erase = false;
    bool alphaLock = false;
};
void applyCoverage(u32* dst, const u32* cov, const LiveStroke& s);

struct LayerRow { int id; int depth; int parentId; };

// Animation is a flip-book: every frame is a whole layer stack (tiles are shared copy-on-write, so a copied
// frame costs almost nothing until it is painted on). The current frame lives in Document::root(); the others
// are parked in `stored` and swapped in when you move to them.
constexpr int kMinFps = 1, kMaxFps = 120, kMaxFrames = 2000;
struct Timeline {
    bool enabled = false;
    int fps = 12;
    int current = 0;
    bool loop = true;
    bool onion = false;                          // onion-skin the neighbouring frames while drawing
    std::vector<std::vector<Layer>> stored;      // one slot per frame; stored[current] is empty
    std::vector<SoundClip> sounds;               // each starts on a frame; inserting or deleting frames carries them along
};

class Document {
public:
    Document(int w, int h, int dpi = 72);
    int width() const { return m_w; }
    int height() const { return m_h; }
    QRect rect() const { return QRect(0, 0, m_w, m_h); }
    int dpi() const { return m_dpi; }
    void setDpi(int d) { m_dpi = d; }
    QString colorSpace() const { return QStringLiteral("sRGB"); }

    // ---- layers ----
    std::vector<Layer>& root() { return m_root; }
    const std::vector<Layer>& root() const { return m_root; }
    Layer* find(int id);
    const Layer* find(int id) const;
    bool locate(int id, std::vector<Layer>*& vec, int& idx, Layer*& parent);
    int addPaintLayer(const QString& name = {}, int aboveId = -1, u32 fill = 0);
    int addFolder(const QString& name = {}, int aboveId = -1);
    int addClippedLayer(int aboveId);
    int duplicateLayer(int id);
    bool removeLayer(int id);
    bool moveLayer(int id, int targetId, bool intoFolder, bool above); // drag/drop reorder
    bool moveLayerStep(int id, int dir);    // dir=+1 raises
    int mergeDown(int id);                  // returns surviving id or -1
    int addMask(int id);
    bool removeMask(int id, bool apply);
    std::vector<LayerRow> rows() const;     // top-first display order
    int activeId() const { return m_active; }
    void setActive(int id) { m_active = id; }
    Layer* active() { return find(m_active); }
    bool editMask() const { return m_editMask; }
    void setEditMask(bool b) { m_editMask = b; }
    int soloId() const { return m_solo; }
    void setSolo(int id) { m_solo = id; }
    int nextId() const { return m_nextId; }
    void setNextId(int n) { m_nextId = n; }
    int newId() { return m_nextId++; }
    bool isEffectivelyLocked(int id) const;     // locked, or inside a locked folder
    bool isEffectivelyVisible(int id) const;
    QString blockReason(int id, bool erase) const; // empty when edits are allowed

    // ---- animation ----
    bool animated() const { return m_tl.enabled; }
    int frameCount() const { return m_tl.enabled ? int(m_tl.stored.size()) : 1; }
    int currentFrame() const { return m_tl.enabled ? m_tl.current : 0; }
    int fps() const { return m_tl.fps; }
    void setFps(int f) { m_tl.fps = std::clamp(f, kMinFps, kMaxFps); }
    bool loopPlayback() const { return m_tl.loop; }
    void setLoopPlayback(bool b) { m_tl.loop = b; }
    bool onionSkin() const { return m_tl.onion; }
    void setOnionSkin(bool b) { m_tl.onion = b; }
    double durationSeconds() const { return double(frameCount()) / double(std::max(1, m_tl.fps)); }
    void enableAnimation(int fps = 12);          // the picture so far becomes frame 1
    void disableAnimation();                     // keeps only the current frame
    bool gotoFrame(int i);                       // not an edit: nothing is added to undo
    int addFrame(bool duplicateCurrent);         // inserted after the current frame and selected; -1 if refused
    bool removeFrame(int i);                     // the last remaining frame can't be removed
    bool moveFrame(int from, int to);
    // One frame, with nothing drawn on it except background (carry) layers: a new animation nobody has touched.
    bool untouched() const;
    // Adds one frame per picture after the current one, with the picture in a layer called `layerName` (above the
    // background layers, below the drawing). An untouched blank frame is replaced. Returns the index of the first new
    // frame, or -1. Used by video import.
    int addPictureFrames(std::vector<Surface> pictures, const QString& layerName);

    // ---- sound (animations only) ----
    const std::vector<SoundClip>& sounds() const { return m_tl.sounds; }
    int addSound(SoundClip clip);                 // returns its id, or -1 (still picture, empty, or over a limit)
    bool removeSound(int id);
    bool moveSound(int id, int startFrame);       // kept inside the animation
    bool setSoundVolume(int id, float volume);

    QImage compositeFrame(int i, bool skipCarry = false) const;   // premultiplied composite of any frame (skipCarry hides paper/background layers)
    const std::vector<Layer>& frameLayers(int i) const;   // layers of frame i (the live ones for the current frame)
    const Timeline& timeline() const { return m_tl; }
    void setTimeline(Timeline t) { m_tl = std::move(t); }  // file loading only
    Timeline& timelineRef() { return m_tl; }               // file loading only

    // ---- selection ----
    std::shared_ptr<const Surface> selection() const { return m_selection; }
    void setSelection(std::shared_ptr<const Surface> s) { m_selection = std::move(s); }
    float selectionAlpha(int x, int y) const;

    // ---- compositing ----
    // Writes the composited tile into out[kTile*kTile] (premultiplied, transparent where nothing is painted).
    void compositeTile(int tx, int ty, u32* out, const LiveStroke* live = nullptr) const;
    QImage composite(const LiveStroke* live = nullptr) const;
    // Composite only layers matching a predicate source: 0 = all visible, 1 = single layer, 2 = reference layers
    QImage compositeSource(int source, int layerId) const;

    // ---- undo support ----
    DocState captureState() const;
    // Restores state; returns the set of tile keys whose composite changed, or all=true when structure changed.
    void restoreState(const DocState& s, std::vector<uint64_t>* dirtyTiles, bool* all);
    static size_t changedTileCount(const DocState& a, const DocState& b);
    static bool sameStructure(const DocState& a, const DocState& b);

    // ---- misc ----
    static void renderList(const std::vector<Layer>& list, int tx, int ty, u32* acc, const LiveStroke* live, int solo, bool forced);
    QImage thumbnail(int maxSide) const;

private:
    int m_w, m_h, m_dpi;
    std::vector<Layer> m_root;
    std::shared_ptr<const Surface> m_selection;
    Timeline m_tl;
    int m_nextId = 1;
    int m_active = -1;
    int m_solo = -1;
    bool m_editMask = false;
};

QString uniqueLayerName(const Document& d, const QString& base);
} // namespace wp
