#include "Region.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace planet;

template <class F> void fields(World &w, F row) {
  row(w.sky.phase, w.sky.lunar, w.sky.sun.x, w.sky.sun.y, w.sky.sun.z,
      w.sky.moon.x, w.sky.moon.y, w.sky.moon.z);
  for (auto &b : w.sky.bodies)
    row(b.p.x, b.p.y, b.p.z, b.v.x, b.v.y, b.v.z, b.heat, b.temp, b.biomass,
        b.knowledge, b.surface, b.below);
  for (auto &c : w.cells)
    row(c.h, c.down, c.basin, c.area, c.plate, c.sediment, c.ore, c.magma,
        c.water, c.ice, c.air, c.ground, c.salt, c.temp, c.rain, c.meanRain,
        c.flow, c.light, c.tide, c.soil, c.plants, c.root, c.branch, c.herd,
        c.hunters, c.fossils, c.lineage, c.isolated, c.bridge, c.grazers.genes,
        c.grazers.knowledge, c.houses, c.underground, c.grazers.culture.origin,
        c.grazers.culture.intelligence, c.grazers.culture.cooperation,
        c.grazers.culture.tools, c.grazers.culture.technology,
        c.grazers.culture.calls[0], c.grazers.culture.calls[1],
        c.grazers.culture.calls[2]);
}
int main(int argc, char **argv) try {
  if (argc < 2)
    throw std::runtime_error(
        "planet OUTPUT [--seed N --depth 4 --epochs 60 --period 4 --spin 0.25 "
        "| --resume FILE] [--until 240 --ms N --players N --build CELL "
        "--remove CELL --core CELL --section CELL]");
  std::string out = argv[1], resume;
  int core = -1, section = -1;
  int seed = 73, depth = 4, epochs = 60, period = 4, target = 240, ms = -1,
      players = 1, step = 0;
  double spin = .25;
  std::vector<std::pair<int, bool>> edits;
  bool settings = false;
  for (int i = 2; i < argc; i += 2) {
    std::string key = argv[i];
    if (i + 1 == argc)
      throw std::runtime_error("missing value");
    std::string v = argv[i + 1];
    if (key == "--resume")
      resume = v;
    else if (key == "--section")
      section = std::stoi(v);
    else if (key == "--core")
      core = std::stoi(v);
    else if (key == "--until")
      target = std::stoi(v);
    else if (key == "--ms")
      ms = std::stoi(v);
    else if (key == "--players")
      players = std::stoi(v);
    else if (key == "--build" || key == "--remove")
      edits.emplace_back(std::stoi(v), key == "--build");
    else {
      settings = true;
      if (key == "--seed")
        seed = std::stoi(v);
      else if (key == "--depth")
        depth = std::stoi(v);
      else if (key == "--epochs")
        epochs = std::stoi(v);
      else if (key == "--period")
        period = std::stoi(v);
      else if (key == "--spin")
        spin = std::stod(v);
      else
        throw std::runtime_error("unknown option " + key);
    }
  }
  std::ifstream input;
  if (!resume.empty()) {
    input.open(resume);
    std::string version;
    if (settings ||
        !(input >> version >> seed >> depth >> epochs >> period >> spin >>
          step) ||
        version != "Planet2")
      throw std::runtime_error("invalid checkpoint or conflicting settings");
  }
  if (depth < 1 || depth > 6 || epochs < 1 || epochs > 1000 || period < 1 ||
      step < 0 || target < step || target > 10000000 || players < 0 ||
      !std::isfinite(spin) || std::abs(spin) > 100)
    throw std::runtime_error("invalid settings or target");
  World w(seed, depth, epochs, period, spin);
  w.step = step;
  std::string history;
  if (!resume.empty()) {
    fields(w, [&](auto &...args) { (input >> ... >> args); });
    std::string tag;
    if (!(input >> tag) || tag != "events")
      throw std::runtime_error("truncated checkpoint");
    for (auto &c : w.cells)
      if (c.down < -1 || c.down >= w.size() || c.basin < 0 ||
          c.basin >= w.size())
        throw std::runtime_error("bad drainage index");
    std::string line;
    while (std::getline(input, line) && line != "mesh")
      if (!line.empty())
        history += line + "\n";
    if (line != "mesh")
      throw std::runtime_error("missing event boundary");
  }
  for (auto [i, build] : edits)
    if (!players || step < epochs || !w.edit(i, build))
      throw std::runtime_error("rejected edit");
  auto start = std::chrono::steady_clock::now();
  while (players && w.step < target &&
         (ms < 0 || std::chrono::steady_clock::now() - start <
                        std::chrono::milliseconds(ms)))
    w.tick(players);
  if (section >= 0) {
    if (section >= w.size() || w.cells[section].down < 0)
      throw std::runtime_error("section needs a downstream edge");
    V a = w.grid.points[section], b = w.grid.points[w.cells[section].down];
    V mid = (a + b).unit(), across = a.cross(b).unit() * (b - a).length();
    // Cut perpendicular to the conduit at the midpoint of the edge.
    std::ofstream csv;
    csv.exceptions(std::ios::failbit | std::ios::badbit);
    csv.open(out + ".csv");
    csv << "Planet2," << seed << "," << depth << "," << w.step << "," << section
        << "\n";
    csv << "column,depth,rock,ore,fossils,saturated,discharge\n";
    for (int x = -40; x <= 40; x++) {
      Column col(w, (mid + across * (x / 100.)).unit());
      for (int d = 0; d <= 2700; d += d < 260 ? 2 : 20) {
        auto s = col.at(d);
        csv << x << "," << d << "," << s.rock << "," << s.ore << ","
            << s.fossils << "," << s.saturated << "," << s.discharge << "\n";
      }
    }
    csv.close();
  }
  if (core >= w.size())
    throw std::runtime_error("core outside grid");
  if (core >= 0)
    for (double d :
         {5., 25., 50., 100., 120., 200., 500., 800., 1500., 2200.}) {
      auto s = sample(w, w.grid.points[core], d);
      std::cout << d << " m " << s.rock << " ore=" << s.ore
                << " fossils=" << s.fossils << " saturated=" << s.saturated
                << " flux=" << s.discharge << "\n";
    }
  std::map<int, int> societies;
  int settlements = 0, channels = 0;
  for (auto &c : w.cells) {
    settlements += c.settlement();
    channels += c.underground > 0;
    if (c.civilization())
      societies[c.grazers.culture.origin]++;
  }
  std::cout << channels << " flowing channels, " << settlements
            << " cells with settlement estimates, " << societies.size()
            << " origins with civilization estimates (aggregate indicators, not observed constructions)\n";
  std::ofstream file;
  file.exceptions(std::ios::badbit | std::ios::failbit);
  file.open(out + ".tmp");
  file << std::setprecision(17) << "Planet2 " << seed << " " << depth << " "
       << epochs << " " << period << " " << spin << " " << w.step << "\n";
  fields(w, [&](auto... args) {
    ((file << args << " "), ...);
    file << "\n";
  });
  file << "events\n" << history;
  for (auto e : w.events)
    file << e.step << " " << e.cell << " " << e.kind << "\n";
  file << "mesh\n";
  for (V p : w.grid.points)
    file << p.x << " " << p.y << " " << p.z << "\n";
  for (auto [a, b, c] : w.grid.faces)
    file << a << " " << b << " " << c << "\n";
  file.close();
  std::filesystem::rename(out + ".tmp", out);
  std::cout << w.size() << " cells, completed step " << w.step << " / "
            << target << "\n";
} catch (std::exception &e) {
  std::cerr << e.what() << "\n";
  return 1;
}
