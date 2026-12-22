// Monotone cubic (PCHIP) response curve with a 1024-step lookup table. Used for tablet pressure
// response and for the per-brush pressure -> size / opacity / flow curves.
#pragma once
#include <QJsonArray>
#include <QPointF>
#include <vector>

namespace wp {
class Curve {
public:
    Curve();
    static Curve linear();
    static Curve soft();
    static Curve firm();
    const std::vector<QPointF>& points() const { return m_pts; }
    void setPoints(std::vector<QPointF> pts);
    // Move a control point (endpoints keep x). Returns the new index.
    int movePoint(int idx, QPointF p);
    int addPoint(QPointF p);
    void removePoint(int idx);
    float eval(float x) const {
        if (x <= 0.f) return m_lut[0];
        if (x >= 1.f) return m_lut[kLut - 1];
        const float f = x * (kLut - 1);
        const int i = int(f);
        const float t = f - i;
        return m_lut[i] + (m_lut[i + 1] - m_lut[i]) * t;
    }
    bool isLinear() const;
    bool operator==(const Curve& o) const { return m_pts == o.m_pts; }
    QJsonArray toJson() const;
    static Curve fromJson(const QJsonArray& a);

private:
    static constexpr int kLut = 1025;
    void rebuild();
    std::vector<QPointF> m_pts;
    std::vector<float> m_lut;
};
} // namespace wp
