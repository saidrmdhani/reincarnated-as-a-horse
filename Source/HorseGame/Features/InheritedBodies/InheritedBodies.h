#pragma once
// A deliberately limited reconstruction of the planet's aggregate grazer traits.
// The aggregate does not record a species, skeleton, gait, individual ancestry,
// or a fossil identity. Geometry here is a speculative diagram, not measurement.
#include "../Planet/World.h"
#include <array>
#include <cmath>
#include <vector>

namespace inheritedbodies {
struct Point { double x = 0, y = 0, z = 0; };
struct Segment { Point from, to; };
struct Body {
    bool present = false;
    bool speculative = true;
    int origin = 0; // Culture's inherited founding-population marker, not a pedigree.
    int genes = 0;
    bool support = false, appendages = false, photosensors = false, digestion = false;
    // Abstract profile. Four supporting strokes are a speculative visualization,
    // not a claim that the population has four limbs or walks in any particular way.
    double length = 0, height = 0;
    std::array<Segment, 4> contacts{};
    int contactCount = 0;
};

// Build a reconstruction only after the caller establishes a living subject.
// The model does not record a limb count, so four support strokes are a diagram.
inline Body fromTraits(int origin, int genes) {
    Body b;
    b.present = true;
    b.origin = origin;
    b.genes = genes & 15;
    b.support = (b.genes & 1) != 0;
    b.appendages = (b.genes & 2) != 0;
    b.photosensors = (b.genes & 4) != 0;
    b.digestion = (b.genes & 8) != 0;
    // A shape convention rather than measured anatomy. Keep every end on the
    // same ground plane as proportions change, including long and short bodies.
    b.length = b.support ? 1.25 : 1.0;
    b.height = b.support ? .8 : .55;
    if (b.support && b.appendages) {
        for (int i = 0; i < 4; ++i) {
            const double x = (i < 2 ? -.35 : .35) * b.length;
            const double y = (i % 2 ? .18 : -.18);
            b.contacts[i] = {{x, y, b.height * .5}, {x, y, 0}};
        }
        b.contactCount = 4;
    }
    return b;
}
inline Body sample(const planet::Cell& cell) {
    if (!(std::isfinite(cell.herd) && cell.herd > 0 && std::isfinite(cell.h) && cell.h > 0))
        return {};
    return fromTraits(cell.grazers.culture.origin, cell.grazers.genes);
}

struct Triangle { unsigned a, b, c; };
struct Reconstruction {
    bool speculative = true;
    std::vector<Point> vertices;
    std::vector<Triangle> triangles;
};
// A small, original abstract body blockout for a future renderer. The parent
// simulation has no skeleton or limb count: this mesh must be labelled speculative.
// Units are arbitrary; the floor is z=0. Every limb shares a socket and reaches
// that floor. It has no eyes, head, species, gait or other unrecorded anatomy.
inline Reconstruction reconstruct(const Body& b) {
    Reconstruction out;
    if (!b.present) return out;
    auto box = [&](Point low, Point high) {
        const unsigned first = static_cast<unsigned>(out.vertices.size());
        out.vertices.insert(out.vertices.end(), {
            {low.x, low.y, low.z}, {high.x, low.y, low.z},
            {high.x, high.y, low.z}, {low.x, high.y, low.z},
            {low.x, low.y, high.z}, {high.x, low.y, high.z},
            {high.x, high.y, high.z}, {low.x, high.y, high.z}});
        constexpr unsigned faces[][3] = {{0,2,1},{0,3,2},{4,5,6},{4,6,7},
            {0,1,5},{0,5,4},{1,2,6},{1,6,5},
            {2,3,7},{2,7,6},{3,0,4},{3,4,7}};
        for (const auto& face : faces)
            out.triangles.push_back({first + face[0], first + face[1], first + face[2]});
    };
    box({-.5 * b.length, -.25, b.height * .5}, {.5 * b.length, .25, b.height});
    for (int i = 0; i < b.contactCount; ++i) {
        const auto& limb = b.contacts[i];
        box({limb.to.x - .05, limb.to.y - .05, limb.to.z},
            {limb.from.x + .05, limb.from.y + .05, limb.from.z});
    }
    return out;
}

// A shared inherited marker supports identifying related populations, but it
// does not establish degree of relationship or reconstruct a lineage tree.
inline bool related(const Body& a, const Body& b) {
    return a.present && b.present && a.origin > 0 && a.origin == b.origin;
}
struct GuideEntry {
    Body body;
    std::vector<int> occupiedCells;
    bool exactAncestryKnown = false;
    bool fossilIdentityKnown = false;
};
inline GuideEntry guide(const planet::World& world, int cellIndex) {
    GuideEntry out;
    if (cellIndex < 0 || cellIndex >= world.size()) return out;
    out.body = sample(world.cells[cellIndex]);
    if (!out.body.present || out.body.origin <= 0) return out;
    for (int i = 0; i < world.size(); ++i) {
        const Body other = sample(world.cells[i]);
        if (related(out.body, other)) out.occupiedCells.push_back(i);
    }
    return out;
}
} // namespace inheritedbodies
