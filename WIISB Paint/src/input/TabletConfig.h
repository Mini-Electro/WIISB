// Tablet profiles and the user's pen settings.
#pragma once
#include "core/Curve.h"
#include <QList>
#include <QString>

namespace wp {
struct TabletProfile {
    QString id, name, summary;
    int advertisedLevels = 0;
    bool tilt = false;
    int expressKeys = 0;
    bool ring = false, roundKey = false;
    int penButtons = 0;
    double activeWidthIn = 0, activeHeightIn = 0;
    bool screenless = true;
};
QList<TabletProfile> tabletProfiles();
const TabletProfile& profileById(const QString& id);

enum class CurvePreset { Soft = 0, Linear = 1, Firm = 2, Custom = 3 };
enum class ApiPref { Auto = 0, WindowsInk = 1, QtTablet = 2, MouseOnly = 3 };
enum class CursorStyle { Outline = 0, Dot = 1, Cross = 2, OutlineDot = 3 };

struct TabletConfig {
    QString profileId = "gaomon_m10k_2018";
    CurvePreset preset = CurvePreset::Linear;
    Curve custom;                      // editable response curve
    ApiPref api = ApiPref::Auto;
    float mousePressure = 0.6f;
    float noPressurePenValue = 0.7f;   // used when a pen reports no pressure data at all
    CursorStyle cursor = CursorStyle::OutlineDot;
    bool showPressure = false;         // status bar readout
    bool leftHanded = false;           // mirrored workspace + reversed key guide
    bool firstRunDone = false;
    bool askedUse = false;             // the "do you use a tablet?" question has been answered
    ApiPref penApi = ApiPref::Auto;    // what to go back to when the tablet is switched on again
    bool usesTablet() const { return api != ApiPref::MouseOnly; }
    void setUsesTablet(bool on) {
        if (on == usesTablet()) return;
        if (on) api = penApi == ApiPref::MouseOnly ? ApiPref::Auto : penApi;
        else { penApi = api; api = ApiPref::MouseOnly; }
    }
    Curve effectiveCurve() const {
        switch (preset) {
        case CurvePreset::Soft: return Curve::soft();
        case CurvePreset::Firm: return Curve::firm();
        case CurvePreset::Custom: return custom;
        default: return Curve::linear();
        }
    }
};
} // namespace wp
