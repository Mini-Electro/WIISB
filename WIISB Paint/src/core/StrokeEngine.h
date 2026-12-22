// The one brush engine. Turns a time-stamped sample stream into dabs and stamps them into a
// coverage surface (or smudges a layer plane). Output depends only on the ordered samples, never on
// how they were batched, so replays are exactly reproducible.
#pragma once
#include "Brush.h"
#include "Surface.h"
#include <QPointF>
#include <QRect>
#include <vector>

namespace wp {
struct InputSample {
    double x = 0, y = 0;   // document pixels
    float pressure = 1.f;  // 0..1 as received (profile curve is applied by the engine)
    double tMs = 0;
};

struct StrokeParams {
    BrushPreset brush;
    double size = 20;              // diameter in document pixels
    double angleOffset = 0;        // manual tip angle, degrees (added to the preset angle)
    double stabilisation = -1;     // 0..100; <0 uses the preset value
    double viewScale = 1.0;        // screen px per document px (stabiliser works in screen space)
    Curve tabletCurve;             // global pressure response (Soft/Linear/Firm/custom)
    bool constantPressure = false; // mouse: pressure fixed at `fixedPressure`
    float fixedPressure = 1.f;
    uint32_t seed = 1;
};

struct Dab {
    float x, y, size, alpha, angle, arc, pressure;
};

class StrokeEngine {
public:
    // cov: coverage surface (alpha channel) for Paint/Eraser. target: layer plane for Smudge.
    StrokeEngine(const StrokeParams& p, Surface* cov, Surface* smudgeTarget, const Surface* selection, QRect bounds);
    void begin(const InputSample& s);
    void add(const InputSample& s);
    void end();                       // flush, catch up the stabiliser, apply the end taper
    QRect takeDirty();
    QRect strokeBounds() const { return m_bounds2; }
    const std::vector<Dab>& dabs() const { return m_dabs; }
    const std::vector<InputSample>& rawSamples() const { return m_raw; }
    double arcLength() const { return m_arc; }
    bool started() const { return m_started; }
    bool finished() const { return m_finished; }
    const StrokeParams& params() const { return m_p; }
    static double dabSize(const StrokeParams& p, float pressure, double speedPxMs, double arc);

private:
    struct Knot { double x, y; float p; double t; double speed; };
    void pushKnot(const Knot& k, bool flush);
    void emitSegment(const Knot& p0, const Knot& p1, const Knot& p2, const Knot& p3, bool corner1, bool corner2);
    void walk(double x0, double y0, float pr0, double sp0, double x1, double y1, float pr1, double sp1, double angle);
    void emitDab(double x, double y, float pressure, double speed, double angle);
    void stamp(const Dab& d, double endFactor);
    void smudgeDab(const Dab& d);
    void restampAll();
    float tablet(float raw) const;

    StrokeParams m_p;
    Surface* m_cov;
    Surface* m_smudge;
    const Surface* m_sel;
    QRect m_bounds;
    QRect m_dirty, m_bounds2;
    std::vector<InputSample> m_raw;
    std::vector<Knot> m_knots;
    std::vector<Dab> m_dabs;
    bool m_started = false, m_finished = false;
    // filter state
    bool m_haveFilter = false;
    double m_fx = 0, m_fy = 0, m_dfx = 0, m_dfy = 0, m_fp = 0, m_lastT = 0, m_lastKnotSpeed = 0;
    double m_stab = 0;
    // resampling state
    double m_carry = 0, m_nextStep = 0, m_arc = 0;
    double m_lastAngle = 0;
    bool m_haveAngle = false;
    // smudge carry (premultiplied float RGBA)
    float m_carryC[4] = {0, 0, 0, 0};
    bool m_carryValid = false;
};
} // namespace wp
