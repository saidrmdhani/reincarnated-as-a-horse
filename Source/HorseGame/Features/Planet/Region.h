#pragma once
#include "World.h"
#include <string_view>

namespace planet {
// Reuse one horizontal lookup for every depth in a column.
struct Stratum {
  std::string_view rock;
  double ore, fossils;
  bool voidSpace, saturated;
  double discharge;
  bool operator==(const Stratum &) const = default;
};
struct Column {
  double sediment, magma, ore, fossils, ground, fold;
  double tunnel = 0, discharge = 0;
  Column(const World &w, V p) {
    auto field = [&](double Cell::*member) {
      return w.grid.field(p, [&](int i) { return w.cells[i].*member; });
    };
    sediment = field(&Cell::sediment);
    magma = field(&Cell::magma);
    ore = field(&Cell::ore);
    fossils = field(&Cell::fossils);
    ground = field(&Cell::ground);
    fold = std::sin(87 * p.x + 34 * p.z + w.seed * .01) +
           std::cos(94 * p.y - 71 * p.z);
    // Every drainage edge belongs to its upstream cell. Inspect the fan
    // on either side of the nearest-vertex boundary, including tributaries.
    auto segment = [&](int i) {
      auto &c = w.cells[i];
      if (!c.karst() || c.down < 0)
        return;
      V a = w.grid.points[i], d = w.grid.points[c.down] - a;
      double t = std::clamp((p - a).dot(d) / d.dot(d), 0., 1.);
      double r = (p - (a + d * t).unit()).length() / d.length();
      double width = .045 + .015 * std::min(4., std::sqrt(double(c.area)));
      if (r >= width)
        return;
      tunnel = std::max(tunnel, 14 * std::sqrt(1 - r * r / (width * width)));
      if (r < width * .7)
        discharge = std::max(discharge, c.underground);
    };
    int center = w.grid.nearest(p);
    segment(center);
    for (int j : w.grid.links[center])
      segment(j);
  }
  Stratum at(double depth) const {
    double cover = std::min(85., sediment * .35);
    double bed = depth - 120;
    if (std::abs(bed) < tunnel) {
      double river = bed >= 0 && bed < 6 ? discharge : 0;
      return {river > 0 ? "river" : "cave", 0, 0, true, river > 0, river};
    }
    if (magma > .22 && std::abs(depth - 2200 - fold * 200) < magma * 480)
      return {"magma", 0, 0, false, false, 0};
    bool porous = sediment > 10 && depth < cover + 180 + fold * 12;
    auto rock = depth < cover ? "sediment"
                : porous      ? "limestone"
                : magma > .2  ? "basalt"
                              : "granite";
    double vein = std::max(0., 1 - std::abs(depth - 800 - fold * 150) / 85);
    return {rock,
            ore * (vein + .1 * std::max(0., 1 - std::abs(depth - cover) / 8)),
            depth < cover ? fossils : 0,
            false,
            porous && ground > 0 && depth > 90 - 85 * ground,
            0};
  }
};
inline Stratum sample(const World &w, V p, double depth) {
  return Column(w, p).at(depth);
}

// Inclusive lattice endpoints make neighboring regions share a full face.
inline std::vector<Stratum> volume(const World &w, int face, int x, int y,
                                   int n, int scale, int layers,
                                   double spacing) {
  std::vector<Stratum> result;
  for (int j = y; j <= y + n; j++)
    for (int i = x; i <= x + n; i++) {
      Column column(w, cube(face, 2. * i / scale - 1, 2. * j / scale - 1));
      for (int z = 0; z < layers; z++)
        result.push_back(column.at(z * spacing));
    }
  return result;
}

// A temporary local simulation owns the transferred mass until coarsening.
// No overlapping copy remains in the parent during the local step.
struct Patch {
  struct Tile {
    double surface, ground, ice, air;
  };
  std::array<Tile, 4> tiles;
  Cell &parent;
  // One unit of herd density represents 100 grazers. Fractional population
  // stays in the coarse reservoir. Only living agents return to it.
  struct Grazer {
    double x, y;
    bool alive = true;
  };
  std::vector<Grazer> residents;
  void graze(uint32_t seed, int step) {
    const auto &traits = parent.grazers;
    for (int i = 0; i < int(residents.size()); i++) {
      auto &animal = residents[i];
      if (!animal.alive)
        continue;
      // Move toward wet forage within sensory range.
      double best = 0;
      int target = -1;
      for (int j = 0; j < 4; j++) {
        double x = (j % 2) * .5 + .25, y = (j / 2) * .5 + .25;
        double distance = std::hypot(x - animal.x, y - animal.y);
        double forage = tiles[j].ground + tiles[j].surface;
        if (distance < traits.perception() && forage > best) {
          target = j;
          best = forage;
        }
      }
      if (target >= 0) {
        animal.x += traits.mobility() * ((target % 2) * .5 + .25 - animal.x);
        animal.y += traits.mobility() * ((target / 2) * .5 + .25 - animal.y);
      }
      if (noise(seed, i, step + 700) <
          parent.hunters * .02 * (1 - traits.perception()))
        animal.alive = false;
      else
        parent.plants = std::max(0., parent.plants - .00002);
    }
  }
  explicit Patch(Cell &c) : parent(c) {
    int count = int(std::min(1000., std::floor(c.herd * 100)));
    for (int i = 0; i < count; i++)
      residents.push_back({noise(29, i), noise(61, i)});
    c.herd -= count / 100.;
    for (auto &t : tiles)
      t = {c.water / 4, c.ground / 4, c.ice / 4, c.air / 4};
    c.water = c.ground = c.ice = c.air = 0;
  }
  Patch(const Patch &) = delete;
  ~Patch() {
    int living = 0;
    for (const auto &animal : residents)
      if (animal.alive)
        ++living;
    parent.herd += living / 100.;
    for (auto t : tiles) {
      parent.water += t.surface;
      parent.ground += t.ground;
      parent.ice += t.ice;
      parent.air += t.air;
    }
  }
  void localMelt(double temperature) {
    for (int i = 0; i < 4; i++) {
      auto &t = tiles[i];
      double melt =
          std::min(t.ice, std::max(0., temperature + (i - 1.5) * .8) * .003);
      t.ice -= melt;
      t.surface += melt;
    }
  }
};

// Advance the atlas and its local site as one deterministic operation. Journal
// replay must use the same local policy as the live atlas.
inline void advanceAtlasStep(World &world, int site) {
  world.tick();
  if (site >= 0 && site < world.size()) {
    auto &cell = world.cells[site];
    Patch local(cell);
    local.localMelt(cell.temp);
    local.graze(world.seed, world.step);
  }
}
} // namespace planet
