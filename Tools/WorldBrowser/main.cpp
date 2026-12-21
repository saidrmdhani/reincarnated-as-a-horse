// The world browser offline: budgeted generation with a resumable save, and a cell readout.
//
//   build/world-browser SAVE [--seed 73] [--depth 4] [--until 240] [--ms N] [--cell C] [--inspect]
//
// Runs (or resumes) the generation in SAVE under an optional time budget, writes SAVE again at a
// completed step, then prints the layers, indicators and outlet at a cell.
#include "Features/WorldBrowser/WorldBrowser.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

int main(int argc, char** argv)
{
    using namespace worldbrowser;
    if (argc < 2 || argv[1][0] == '-')
    {
        std::fprintf(stderr, "usage: %s SAVE [--seed N] [--depth N] [--until STEP] [--ms N] [--cell C] [--inspect]\n", argv[0]);
        return 2;
    }
    const std::string path = argv[1];
    Settings settings;
    double budget = 0;
    int cell = -1;
    bool inspect = false;
    for (int i = 2; i < argc; ++i)
    {
        auto next = [&] { return i + 1 < argc ? argv[++i] : (std::fprintf(stderr, "missing value\n"), std::exit(2), argv[0]); };
        if (!std::strcmp(argv[i], "--seed"))
            settings.seed = uint32_t(std::atoi(next()));
        else if (!std::strcmp(argv[i], "--depth"))
            settings.depth = std::atoi(next());
        else if (!std::strcmp(argv[i], "--until"))
            settings.target = std::atoi(next());
        else if (!std::strcmp(argv[i], "--ms"))
            budget = std::atof(next());
        else if (!std::strcmp(argv[i], "--cell"))
            cell = std::atoi(next());
        else if (!std::strcmp(argv[i], "--inspect"))
            inspect = true;
        else
            return std::fprintf(stderr, "unknown option %s\n", argv[i]), 2;
    }
    if (const std::string bad = validate(settings); !bad.empty())
        return std::fprintf(stderr, "%s\n", bad.c_str()), 2;

    std::ifstream in(path);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const Saved saved = readSave(text, settings);
    Session session(settings);
    if (saved.present && !saved.ok())
        std::printf("save refused: %s. starting fresh\n", saved.refused.c_str());
    if (saved.ok())
    {
        session.resume(saved);
        std::printf("resuming save at step %d\n", saved.step);
        while (session.resuming() && session.error().empty())
            session.advance(session.resumeStep() - session.step());
        if (!session.error().empty())
        {
            std::printf("save refused: %s. starting fresh\n", session.error().c_str());
            session = Session(settings);
        }
    }
    // The budget counts new steps only, as `build/planet --ms` excludes setup.
    const auto start = std::chrono::steady_clock::now();
    auto elapsed = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); };
    session.advance(1 << 30, budget > 0 ? std::function<double()>(elapsed) : std::function<double()>(), budget);
    {
        const std::string tmp = path + ".tmp";
        std::ofstream out(tmp);
        out << saveText(session);
        out.close();
        if (!out || std::rename(tmp.c_str(), path.c_str()) != 0)
            return std::fprintf(stderr, "could not write %s\n", path.c_str()), 1;
    }
    std::printf("seed %u depth %d step %d of %d (%.0f%%), %s, %s, digest %016llx\n", settings.seed, settings.depth, session.step(), settings.target,
                session.progress() * 100, ageText(session.step(), session.world().geology).c_str(),
                session.step() >= settings.target ? "complete" : "budget stop: run again to resume", (unsigned long long)session.digest());

    const auto& w = session.world();
    if (cell < 0)
        return 0;
    std::string why;
    const RegionRef reach = selectReach(w, settings.seed, settings.depth, cell, &why);
    std::printf("cell %d:\n", cell);
    const Layers layers = Layers::defaults();
    for (const LayerProvider* p : layers.visible(inspect))
    {
        const LayerSample s = p->sample(w, cell);
        std::printf("  %-12s %s%s\n", p->label().c_str(), s.supported ? "" : "(no data) ", s.text.c_str());
    }
    const Options plain;
    for (const Indicator& i : Indicators::defaults().at(w, cell))
        std::printf("  %-12s %s\n", signName(i.sign),
                    !i.supported ? ("(no data) " + i.caption).c_str() : i.active ? captionFor(i, plain).c_str() : "(not here)");
    if (!reach.valid())
        std::printf("  reach: %s\n", why.c_str());
    else
    {
        std::printf("  outlet:");
        for (int c : reach.outlet)
            std::printf(" %d", c);
        std::printf("\n");
    }
    return 0;
}
