#pragma once

// The two-client probe's script on the water fixture (seed 73, 3 x 2), engine-free so that
// Tools/StormScars/tests.cpp replays the same script through the core. The probe checks each
// step on every client from that client's own replicated scars; the offline replay proves the
// expectations hold for the fixture, so a probe failure means the game diverged from the core.

#include "Features/StormScars/StormScars.h"

#include <string>
#include <vector>

namespace stormscars::plan
{
struct Step
{
    const char* name;
    std::vector<Hazard> propose; // Proposed in order at the current hour, each sited by the server.
    uint32_t advance;            // Then the clock moves on this many hours.
    bool rebuild;                // Before this step a rider repairs the bridge.
};

inline const std::vector<Step>& steps()
{
    static const std::vector<Step> s = {
        {"flood peak", {Hazard::Flood}, 4, false},
        {"flood recedes", {}, 10, false},
        {"bridge rebuilt", {}, 0, true},
        {"gale", {Hazard::Gale}, 3, false},
        {"fire", {Hazard::Fire}, 4, false},
        {"strike, surge, tornado and slide", {Hazard::Lightning, Hazard::Surge, Hazard::Tornado, Hazard::Landslide}, 2, false},
        {"drought", {Hazard::Drought}, 40, false},
        {"recovery", {}, 250, false},
    };
    return s;
}

// What must hold after step `index`, judged from one peer's scars. Empty when it holds.
// `bridgeLost` is BridgeSpan's own state on that peer.
inline std::string judge(size_t index, const Terrain& t, const Ledger& l, const std::vector<Piece>& p, bool bridgeLost)
{
    const Travel r = travel(t, l, l.hour, p);
    const std::string seen = " (" + r.summary() + ")";
    const int kit = count(p, Mark::BrokenDeckEnd) + count(p, Mark::SnappedPost);
    switch (index)
    {
    case 0: // H01, H11: high water closes the ford and takes the span; the kit shows the loss.
        if (r.ford != Ford::HighWater || r.fordDepth <= 35)
            return "the flood's peak left the ford wadeable" + seen;
        if (r.flooded <= 5 || !r.raisedClear)
            return "the flood must cover the banks and leave the raised route dry" + seen;
        if (!bridgeLost || count(p, Mark::BrokenDeckEnd) != 4 || count(p, Mark::SnappedPost) != 4)
            return "the flood must take the span and leave four broken deck ends and four snapped posts" + seen;
        return {};
    case 1:
        if (r.ford != Ford::Open || count(p, Mark::FloodWater) != 0)
            return "the ford must reopen when the water recedes" + seen;
        if (count(p, Mark::SiltStain) == 0 || count(p, Mark::DebrisLine) == 0)
            return "the receded flood must leave silt and a debris line" + seen;
        if (!bridgeLost || kit != 8)
            return "the kit must stay while the span is lost" + seen;
        return {};
    case 2: // B20: a repair replaces the kit; no stale scar on the crossing.
        if (bridgeLost || kit != 0 || count(p, Mark::CharredTimber) != 0)
            return "the rebuilt span must carry no broken ends, snapped posts or charred timber" + seen;
        return {};
    case 3: // H05: fallen timber across the main trail, never on the raised route.
        if (r.timberOnTrail < 1 || !r.raisedClear || count(p, Mark::Blowdown) == 0)
            return "the gale must drop timber on the main trail and leave the raised route clear" + seen;
        return {};
    case 4: // H07
        if (r.burned <= 3)
            return "the fire must burn ground" + seen;
        return {};
    case 5: // H04, H03, H06 and the slide.
        if (count(p, Mark::StrikeScar) == 0)
            return "the strike must leave a scar" + seen;
        if (r.flooded <= 5)
            return "the surge must inundate low ground" + seen;
        if (count(p, Mark::TrackScar) == 0)
            return "the tornado must leave a track" + seen;
        if (count(p, Mark::Scree) == 0 || count(p, Mark::SlideScar) == 0)
            return "the slide must leave scree and a bare scar" + seen;
        // The surge's water cuts the raised route here; the offline tests keep scree off it.
        return {};
    case 6: // H02
        if (r.ford != Ford::ExposedBed || count(p, Mark::Waterline) == 0)
            return "the drought must expose the ford's bed and show the waterline" + seen;
        return {};
    case 7: // Recovery: grass returns to the burn, the timber has rotted, nothing is dangerous.
        if (count(p, Mark::PioneerGrass) == 0)
            return "pioneer grass must return to the burn" + seen;
        if (r.timberOnTrail != 0 || r.dangers != 0)
            return "the trail must be clear and safe again" + seen;
        return {};
    default:
        return "no such step";
    }
}
} // namespace stormscars::plan
