#include "Brush.h"
#include <QJsonArray>

namespace wp {
QJsonObject BrushPreset::toJson() const {
    QJsonObject o;
    o["id"] = id; o["name"] = name; o["tags"] = QJsonArray::fromStringList(tags);
    o["favourite"] = favourite; o["builtin"] = builtin; o["kind"] = int(kind);
    o["size"] = size; o["minSize"] = minSize; o["hardness"] = hardness; o["spacing"] = spacing;
    o["roundness"] = roundness; o["angle"] = angle; o["followDirection"] = followDirection;
    o["squareTip"] = squareTip; o["antialias"] = antialias; o["snapToGrid"] = snapToGrid;
    o["opacity"] = opacity; o["flow"] = flow;
    o["sizePressure"] = sizePressure; o["opacityPressure"] = opacityPressure; o["flowPressure"] = flowPressure;
    o["speedSize"] = speedSize;
    o["sizeCurve"] = sizeCurve.toJson(); o["opacityCurve"] = opacityCurve.toJson(); o["flowCurve"] = flowCurve.toJson();
    o["taperStart"] = taperStart; o["taperStartMin"] = taperStartMin; o["taperEnd"] = taperEnd; o["taperEndMin"] = taperEndMin;
    o["stabilisation"] = stabilisation; o["pressureSmooth"] = pressureSmooth;
    o["texture"] = int(texture); o["texScale"] = texScale; o["texDepth"] = texDepth; o["texPressure"] = texPressure;
    o["smudgeStrength"] = smudgeStrength; o["smudgePickup"] = smudgePickup;
    if (suggestColour.isValid()) o["suggestColour"] = suggestColour.name();
    o["applySuggestedColour"] = applySuggestedColour;
    return o;
}
BrushPreset BrushPreset::fromJson(const QJsonObject& o) {
    BrushPreset b;
    auto d = [&](const char* k, double def) { return o.contains(k) ? o[k].toDouble(def) : def; };
    auto bl = [&](const char* k, bool def) { return o.contains(k) ? o[k].toBool(def) : def; };
    b.id = o["id"].toString(); b.name = o["name"].toString();
    for (auto v : o["tags"].toArray()) b.tags << v.toString();
    b.favourite = bl("favourite", false); b.builtin = bl("builtin", false);
    b.kind = BrushKind(std::clamp(o["kind"].toInt(0), 0, 2));
    b.size = d("size", 20); b.minSize = d("minSize", 0.2); b.hardness = d("hardness", 0.9); b.spacing = d("spacing", 0.1);
    b.roundness = d("roundness", 1); b.angle = d("angle", 0); b.followDirection = bl("followDirection", false);
    b.squareTip = bl("squareTip", false); b.antialias = bl("antialias", true); b.snapToGrid = bl("snapToGrid", false);
    b.opacity = d("opacity", 1); b.flow = d("flow", 1);
    b.sizePressure = d("sizePressure", 1); b.opacityPressure = d("opacityPressure", 0); b.flowPressure = d("flowPressure", 0);
    b.speedSize = d("speedSize", 0);
    if (o.contains("sizeCurve")) b.sizeCurve = Curve::fromJson(o["sizeCurve"].toArray());
    if (o.contains("opacityCurve")) b.opacityCurve = Curve::fromJson(o["opacityCurve"].toArray());
    if (o.contains("flowCurve")) b.flowCurve = Curve::fromJson(o["flowCurve"].toArray());
    b.taperStart = d("taperStart", 0); b.taperStartMin = d("taperStartMin", 0.2);
    b.taperEnd = d("taperEnd", 0); b.taperEndMin = d("taperEndMin", 0.05);
    b.stabilisation = d("stabilisation", 0); b.pressureSmooth = d("pressureSmooth", 0.2);
    b.texture = TexKind(std::clamp(o["texture"].toInt(0), 0, 3));
    b.texScale = d("texScale", 1); b.texDepth = d("texDepth", 0); b.texPressure = d("texPressure", 0);
    b.smudgeStrength = d("smudgeStrength", 0.6); b.smudgePickup = d("smudgePickup", 0.5);
    if (o.contains("suggestColour")) b.suggestColour = QColor(o["suggestColour"].toString());
    b.applySuggestedColour = bl("applySuggestedColour", false);
    return b;
}

QList<BrushPreset> builtinBrushes() {
    QList<BrushPreset> v;
    auto mk = [&](const char* id, const char* name, std::initializer_list<const char*> tags) {
        BrushPreset b;
        b.id = id; b.name = name;
        for (auto t : tags) b.tags << t;
        return b;
    };
    { // Blue Draft
        auto b = mk("blue-draft", "Blue Draft", {"sketch", "pencil"});
        b.size = 12; b.minSize = 0.4; b.hardness = 0.75; b.spacing = 0.07;
        b.opacity = 0.85; b.flow = 0.38;
        b.sizePressure = 0.6; b.opacityPressure = 0.7; b.flowPressure = 0.5;
        b.texture = TexKind::Paper; b.texScale = 1.1; b.texDepth = 0.75; b.texPressure = 0.5;
        b.stabilisation = 4; b.pressureSmooth = 0.25;
        b.suggestColour = QColor(0x4A, 0x7B, 0xD8); b.applySuggestedColour = true;
        v << b;
    }
    { // Graphite HB
        auto b = mk("graphite-hb", "Graphite HB", {"sketch", "pencil", "shade"});
        b.size = 6; b.minSize = 0.5; b.hardness = 0.85; b.spacing = 0.06;
        b.opacity = 0.95; b.flow = 0.45;
        b.sizePressure = 0.5; b.opacityPressure = 0.9; b.flowPressure = 0.6;
        b.texture = TexKind::Paper; b.texScale = 1.0; b.texDepth = 0.85; b.texPressure = 0.85;
        b.stabilisation = 3;
        v << b;
    }
    { // Broad Graphite
        auto b = mk("broad-graphite", "Broad Graphite", {"pencil", "shade"});
        b.size = 46; b.minSize = 0.55; b.hardness = 0.8; b.spacing = 0.05;
        b.roundness = 0.28; b.angle = 35; b.followDirection = false;
        b.opacity = 0.9; b.flow = 0.3;
        b.sizePressure = 0.25; b.opacityPressure = 0.8; b.flowPressure = 0.7;
        b.texture = TexKind::Paper; b.texScale = 1.3; b.texDepth = 0.8; b.texPressure = 0.9;
        b.stabilisation = 2;
        v << b;
    }
    { // Ribbon Ink
        auto b = mk("ribbon-ink", "Ribbon Ink", {"ink", "line"});
        b.size = 14; b.minSize = 0.04; b.hardness = 1.0; b.spacing = 0.04;
        b.opacity = 1; b.flow = 1;
        b.sizePressure = 1.0; b.speedSize = -0.12;
        b.taperStart = 2.5; b.taperStartMin = 0.15; b.taperEnd = 5.0; b.taperEndMin = 0.03;
        b.stabilisation = 28; b.pressureSmooth = 0.35;
        v << b;
    }
    { // Fineliner
        auto b = mk("fineliner", "Fineliner", {"ink", "line", "detail"});
        b.size = 4; b.minSize = 0.85; b.hardness = 1.0; b.spacing = 0.05;
        b.sizePressure = 0.12; b.opacity = 1; b.flow = 1;
        b.stabilisation = 12; b.pressureSmooth = 0.4;
        v << b;
    }
    { // Flat Marker
        auto b = mk("flat-marker", "Flat Marker", {"marker", "colour"});
        b.size = 30; b.minSize = 0.8; b.hardness = 1.0; b.spacing = 0.06;
        b.roundness = 0.22; b.angle = 45; b.followDirection = false;
        b.opacity = 0.95; b.flow = 0.95;
        b.sizePressure = 0.12; b.opacityPressure = 0.25;
        b.stabilisation = 8;
        v << b;
    }
    { // Soft Airbrush
        auto b = mk("soft-airbrush", "Soft Airbrush", {"colour", "shade"});
        b.size = 110; b.minSize = 0.35; b.hardness = 0.0; b.spacing = 0.07;
        b.opacity = 1; b.flow = 0.1;
        b.sizePressure = 0.4; b.flowPressure = 0.75;
        b.stabilisation = 6;
        v << b;
    }
    { // Dry Paint
        auto b = mk("dry-paint", "Dry Paint", {"paint", "texture"});
        b.size = 44; b.minSize = 0.6; b.hardness = 0.8; b.spacing = 0.07;
        b.roundness = 0.55; b.angle = 0; b.followDirection = true;
        b.opacity = 1; b.flow = 0.85;
        b.sizePressure = 0.35; b.opacityPressure = 0.2;
        b.texture = TexKind::Bristle; b.texScale = 1.0; b.texDepth = 0.9; b.texPressure = 0.95;
        b.stabilisation = 10;
        v << b;
    }
    { // Pixel
        auto b = mk("pixel", "Pixel", {"pixel", "hard"});
        b.size = 4; b.minSize = 1.0; b.hardness = 1.0; b.spacing = 0.25;
        b.squareTip = true; b.antialias = false; b.snapToGrid = true;
        b.sizePressure = 0; b.opacity = 1; b.flow = 1;
        v << b;
    }
    { // Blender
        auto b = mk("blender", "Blender", {"blend", "smudge"});
        b.kind = BrushKind::Smudge;
        b.size = 44; b.minSize = 0.5; b.hardness = 0.55; b.spacing = 0.08;
        b.sizePressure = 0.3; b.opacity = 1; b.flow = 1;
        b.smudgeStrength = 0.7; b.smudgePickup = 0.5;
        b.stabilisation = 6;
        v << b;
    }
    return v;
}

BrushPreset defaultEraser() {
    BrushPreset b;
    b.id = "eraser"; b.name = "Eraser"; b.kind = BrushKind::Eraser; b.tags << "erase";
    b.size = 30; b.minSize = 0.3; b.hardness = 0.95; b.spacing = 0.06;
    b.sizePressure = 0.6; b.opacity = 1; b.flow = 1; b.stabilisation = 4;
    return b;
}
} // namespace wp
