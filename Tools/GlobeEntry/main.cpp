// The GlobeEntry region tool: which region a seed picks, its starts and route, and an OBJ of the
// route's tiles and the far field for a preview.
//
//   build/globe-entry [--seed 73] [--depth 4] [--step 240]          summary and route readout
//   build/globe-entry obj build/globe-entry.obj [--seed 73] ...       route tiles plus far field
#include "Features/GlobeEntry/GlobeEntry.h"
#include <cstdio>
#include <cstring>
#include <fstream>

using namespace globeentry;

int main(int argc, char** argv)
{
    Settings s;
    const char* obj = nullptr;
    for (int i = 1; i < argc; ++i)
    {
        auto next = [&](int& v) { v = i + 1 < argc ? std::atoi(argv[++i]) : v; };
        if (!std::strcmp(argv[i], "obj") && i + 1 < argc)
            obj = argv[++i];
        else if (!std::strcmp(argv[i], "--seed"))
        {
            int v = int(s.seed);
            next(v);
            s.seed = uint32_t(v);
        }
        else if (!std::strcmp(argv[i], "--depth"))
            next(s.depth);
        else if (!std::strcmp(argv[i], "--step"))
            next(s.step);
        else
        {
            std::fprintf(stderr, "usage: globe-entry [obj FILE] [--seed N] [--depth N] [--step N]\n");
            return 2;
        }
    }
    const planetground::Snapshot snap = planetground::simulate(s.seed, s.depth, s.step);
    const Region r = chooseRegion(snap, s);
    if (!r.ok())
    {
        std::fprintf(stderr, "no region: %s\n", r.error.c_str());
        return 1;
    }
    const genfield::Field f = fieldFor(r);
    std::printf("seed %u depth %d step %d world %016llx region %016llx\n", s.seed, s.depth, s.step,
                static_cast<unsigned long long>(planetground::digest(snap)), static_cast<unsigned long long>(digest(r)));
    std::printf("cell %d: %.0f m, %.1f C, rain %.3f, %d upstream cells, drains to cell %d; edge %d from face %d to face %d\n", r.cell,
                r.elevation, r.temperature, r.rain, r.area, r.down, r.edge, r.faces.a, r.faces.b);
    for (const Start& st : r.starts)
        std::printf("start %.0f %.0f %.1f\n", st.x, st.y, st.z);
    for (double x = r.routeFrom; x <= r.routeTo; x += 1000)
    {
        const planetground::Readout at = r.ground->readout(x, 0);
        std::printf("route x %6.0f: face %d u %+.6f v %+.6f cell %4d, %.1f m, Z %.1f cm, tile %lld\n", x, at.surface.face, at.surface.u,
                    at.surface.v, at.cell, at.elevation, genfield::detail::height(f, x, 0),
                    static_cast<long long>(streaming::tileAt(f, x, 0).x));
    }
    if (!obj)
        return 0;
    std::ofstream out(obj);
    size_t n = 0;
    auto put = [&](const std::vector<genfield::Vertex>& vs) {
        for (const genfield::Vertex& v : vs)
            out << "v " << v.x / 100 << ' ' << v.y / 100 << ' ' << v.z / 100 << ' ' << v.colour.r / 255.0 << ' ' << v.colour.g / 255.0 << ' '
                << v.colour.b / 255.0 << '\n';
        for (size_t i = 0; i < vs.size(); i += 3, n += 3)
            out << "f " << n + 1 << ' ' << n + 2 << ' ' << n + 3 << '\n';
    };
    for (int64_t ty = -2; ty <= 1; ++ty)
        for (int64_t tx = streaming::tileAt(f, r.routeFrom, 0).x - 1; tx <= streaming::tileAt(f, r.routeTo, 0).x; ++tx)
            put(streaming::visualMesh(f, {tx, ty}, std::abs(ty + 0.5) > 1 ? 2 : 0));
    put(farField(*r.ground, 0, 0).mesh);
    std::printf("wrote %s (%zu triangles, metres)\n", obj, n / 3);
    return 0;
}
