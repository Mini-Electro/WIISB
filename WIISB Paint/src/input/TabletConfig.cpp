#include "TabletConfig.h"

namespace wp {
QList<TabletProfile> tabletProfiles() {
    QList<TabletProfile> v;
    TabletProfile a;
    a.id = "gaomon_m10k_2018";
    a.name = "GAOMON M10K 2018 (AP31 pen)";
    a.summary = "10 x 6.25 in screenless tablet, battery-free AP31 pen, 8,192 advertised pressure levels, "
                "10 express keys, touch ring, round function key, two pen buttons. No pen tilt.";
    a.advertisedLevels = 8192; a.tilt = false; a.expressKeys = 10; a.ring = true; a.roundKey = true; a.penButtons = 2;
    a.activeWidthIn = 10; a.activeHeightIn = 6.25;
    v << a;
    TabletProfile b;
    b.id = "gaomon_m10k_pro";
    b.name = "GAOMON M10K Pro";
    b.summary = "A different model from the M10K 2018, kept as a separate profile. Check your own driver for what it reports; this app only trusts what the input API actually delivers.";
    b.advertisedLevels = 8192; b.tilt = false; b.expressKeys = 10; b.ring = true; b.roundKey = true; b.penButtons = 2;
    b.activeWidthIn = 10; b.activeHeightIn = 6.25;
    v << b;
    TabletProfile c;
    c.id = "generic_pen";
    c.name = "Generic Windows pen / tablet";
    c.summary = "Any pen device Windows reports. Pressure range is read from the input API.";
    c.screenless = false;
    v << c;
    TabletProfile m;
    m.id = "mouse";
    m.name = "Mouse (fixed pressure)";
    m.summary = "A real mouse at a fixed, configurable pressure.";
    m.screenless = false;
    v << m;
    return v;
}
const TabletProfile& profileById(const QString& id) {
    static const QList<TabletProfile> all = tabletProfiles();
    for (auto& p : all) if (p.id == id) return p;
    return all.first();
}
} // namespace wp
