// Prints the grazing pose for preview.py: each joint's whole turn (x y z w) and place, per sample.
#include "Features/ActNatural/Natural.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

int main(int argc, char** argv)
{
    std::ifstream in("Tools/DateGrove/rest-pose.txt");
    std::vector<lowpoly::Joint> rest;
    for (std::string line; std::getline(in, line);)
    {
        lowpoly::Joint j;
        std::istringstream row(line);
        if (line.empty() || line[0] == '#' || !(row >> j.name >> j.parent >> j.at.x >> j.at.y >> j.at.z))
            continue;
        rest.push_back(j);
    }
    actnatural::Poser poser;
    if (!poser.setup(rest))
        return 1;
    // Pairs of "down age".
    for (int i = 1; i + 1 < argc; i += 2)
    {
        const auto turns = poser.pose(std::atof(argv[i]), std::atof(argv[i + 1]));
        std::vector<lowpoly::Quat> whole(rest.size());
        std::vector<lowpoly::Vec> at(rest.size());
        std::printf("sample %s %s\n", argv[i], argv[i + 1]);
        for (size_t b = 0; b < rest.size(); ++b)
        {
            const int up = rest[b].parent;
            at[b] = rest[b].at;
            if (up >= 0)
                whole[b] = whole[size_t(up)], at[b] = at[size_t(up)] + whole[size_t(up)].turn(rest[b].at - rest[size_t(up)].at);
            for (const auto& t : turns)
                if (t.joint == int(b))
                    whole[b] = t.turn * whole[b], at[b] = at[b] + t.shift;
            std::printf("%s %g %g %g %g %g %g %g %g %g %g\n", rest[b].name.c_str(), whole[b].x, whole[b].y, whole[b].z, whole[b].w,
                        at[b].x, at[b].y, at[b].z, rest[b].at.x, rest[b].at.y, rest[b].at.z);
        }
    }
}
