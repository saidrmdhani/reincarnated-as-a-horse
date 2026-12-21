// The ride DateGroveProbe makes through Pine Valley to the grove, checked without Unreal.
//   Tools/check DateGrove/route
#include "horsetest.h"

#include "Features/DateGrove/GroveRoute.h"
#include "Foundation/HorseRules.h"

namespace
{
// True when the straight line from a to b keeps the horse's body clear of every building.
bool clearOfBuildings(probe::Point a, probe::Point b)
{
    for (int i = 0; i <= 64; ++i)
    {
        const double t = i / 64.0, x = a.x + (b.x - a.x) * t, y = a.y + (b.y - a.y) * t;
        for (const auto& bld : pinevalley::kBuildings)
            if (std::fabs(x - bld.x) < bld.half + horse::halfWidth() && std::fabs(y - bld.y) < bld.half + horse::halfWidth())
                return false;
    }
    return true;
}
} // namespace

// #81: in Pine Valley the probe rode straight from its start to the grove, through the stream bank
// and the cabins, and never arrived. Every aim the probe takes keeps it on the trail and off the cabins.
PROPERTY(valleyAimsStayOnTheTrail, 3000)
{
    const double trayX = dategrove::kGroveInValley[0];
    const bool left = g.chance(.5);
    const double atX = g.range(-5500, trayX - dategrove::kClearingFrom - 1);
    const probe::Point at{atX, pinevalley::trailY(float(atX)) + (left ? 1 : -1) * dategrove::kTrailLane};
    const auto aim = dategrove::valleyAim(at.x, trayX, left);
    ht::note("from (%.1f, %.1f) %s lane", at.x, at.y, left ? "left" : "right");
    CHECK(aim.has_value());
    if (!aim)
        return;
    ht::note("aim (%.1f, %.1f)", aim->x, aim->y);
    CHECK(clearOfBuildings(at, *aim));
    for (int i = 0; i <= 16; ++i)
    {
        const double t = i / 16.0, x = at.x + (aim->x - at.x) * t, y = at.y + (aim->y - at.y) * t;
        CHECK(std::fabs(y - pinevalley::trailY(float(x))) + horse::halfWidth() <= pinevalley::kTrailClear);
    }
}

// From where the trail ride hands over, the straight line to the lining-up point is clear too.
TEST(handoverToTheClearingIsClear)
{
    const double trayX = dategrove::kGroveInValley[0], trayY = dategrove::kGroveInValley[1];
    for (bool left : {false, true})
    {
        const double x = trayX - dategrove::kClearingFrom;
        const probe::Point at{x, pinevalley::trailY(float(x)) + (left ? 1 : -1) * dategrove::kTrailLane};
        const probe::Point lineUp = left ? probe::Point{trayX, trayY + dategrove::kLineUpOut} : probe::Point{trayX - dategrove::kLineUpOut, trayY};
        CHECK(clearOfBuildings(at, lineUp));
    }
}

HORSETEST_MAIN()
