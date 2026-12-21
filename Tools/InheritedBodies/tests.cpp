#include "../../Source/HorseGame/Features/InheritedBodies/InheritedBodiesLayer.h"
#include <cassert>
#include <limits>
using namespace inheritedbodies;
int main() {
    planet::Cell a;
    a.h = 1; a.herd = 1; a.grazers.culture.origin = 42; a.grazers.genes = 3;
    const Body first = sample(a), repeat = sample(a);
    assert(first.present && first.speculative && first.origin == 42);
    assert(first.length == repeat.length && first.genes == repeat.genes);
    assert(first.contactCount == 4);
    const auto mesh = reconstruct(first);
    assert(mesh.speculative && mesh.vertices.size() == 40 && mesh.triangles.size() == 60);
    for (const auto& tri : mesh.triangles)
        assert(tri.a < mesh.vertices.size() && tri.b < mesh.vertices.size() && tri.c < mesh.vertices.size());
    for (const auto& v : mesh.vertices) assert(v.z >= 0);
    assert(reconstruct(Body{}).vertices.empty());
    assert(fromTraits(42, 3).length == first.length);
    for (const auto& limb : first.contacts) assert(limb.to.z == 0 && limb.from.z > limb.to.z);
    planet::Cell cousin = a;
    cousin.grazers.genes = 2;
    const Body other = sample(cousin);
    assert(related(first, other));
    assert(first.length != other.length && other.contactCount == 0);
    cousin.grazers.culture.origin = 43;
    assert(!related(first, sample(cousin)));
    cousin.grazers.culture.origin = 0;
    assert(!related(sample(cousin), sample(cousin)));
    cousin.herd = 0;
    assert(!sample(cousin).present);
    cousin.herd = std::numeric_limits<double>::quiet_NaN();
    assert(!sample(cousin).present);
    planet::World w(73, 0, 0);
    w.cells[0] = a; w.cells[1] = a; w.cells[2] = cousin;
    const auto entry = guide(w, 0);
    assert(entry.occupiedCells.size() == 2 && !entry.exactAncestryKnown && !entry.fossilIdentityKnown);
    assert(!guide(w, -1).body.present);
    const auto layer = fieldGuideLayer();
    const auto sampleA = layer->sample(w, 0), sampleB = layer->sample(w, 1);
    assert(sampleA.category == 42 && sampleA.category == sampleB.category);
    assert(sampleA.text.find("ANCESTRY UNKNOWN") != std::string::npos);
    assert(traitLayer()->sample(w, 0).text.find("APPENDAGES") != std::string::npos);
    assert(layer->sample(w, 2).text == "NO LIVING GRAZERS");
    assert(!layer->sample(w, -1).supported);
}
