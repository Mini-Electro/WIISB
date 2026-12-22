// Brush presets. One preset format serves the canvas, the brush editor, the preview strips and the scratch pad.
#pragma once
#include "Curve.h"
#include <QColor>
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace wp {
enum class BrushKind { Paint = 0, Smudge = 1, Eraser = 2 };
enum class TexKind { None = 0, Paper = 1, Bristle = 2, Canvas = 3 };

struct BrushPreset {
    QString id;
    QString name;
    QStringList tags;
    bool favourite = false;
    bool builtin = true;
    BrushKind kind = BrushKind::Paint;

    // tip
    double size = 20;          // diameter in document pixels (default for the preset)
    double minSize = 0.2;      // fraction of size reached at zero pressure
    double hardness = 0.9;     // 0 feathered .. 1 hard
    double spacing = 0.1;      // fraction of current diameter
    double roundness = 1.0;    // 1 round, small = flat/chisel
    double angle = 0.0;        // degrees, manual tip angle (no tilt on this tablet)
    bool followDirection = false; // tip angle = stroke direction + angle
    bool squareTip = false;
    bool antialias = true;
    bool snapToGrid = false;

    double opacity = 1.0;      // stroke opacity ceiling
    double flow = 1.0;         // per-dab build-up

    // dynamics
    double sizePressure = 1.0;     // 0 = constant width, 1 = full pressure response
    double opacityPressure = 0.0;
    double flowPressure = 0.0;
    double speedSize = 0.0;        // -1 thinner when fast .. +1 wider when fast
    Curve sizeCurve, opacityCurve, flowCurve;
    double taperStart = 0.0;       // length in multiples of size
    double taperStartMin = 0.2;
    double taperEnd = 0.0;
    double taperEndMin = 0.05;
    double stabilisation = 0.0;    // 0 = raw
    double pressureSmooth = 0.2;   // smoothing of pressure (separate from position)

    // texture
    TexKind texture = TexKind::None;
    double texScale = 1.0;
    double texDepth = 0.0;
    double texPressure = 0.0;      // how much pressure fills in the grain

    // smudge / blender
    double smudgeStrength = 0.6;
    double smudgePickup = 0.5;

    QColor suggestColour;          // optional: applied when the preset is chosen
    bool applySuggestedColour = false;

    QJsonObject toJson() const;
    static BrushPreset fromJson(const QJsonObject& o);
    bool isEraser() const { return kind == BrushKind::Eraser; }
};

QList<BrushPreset> builtinBrushes();
BrushPreset defaultEraser();
} // namespace wp
