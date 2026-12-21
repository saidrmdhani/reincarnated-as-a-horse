// Minimal native test and property-testing kit for pure gameplay code. No engine, no dependencies.
//
//   #include "horsetest.h"
//   TEST(gallopIsFastest) { CHECK(horse::speed(horse::Gait::Gallop) > horse::speed(horse::Gait::Canter)); }
//   PROPERTY(reachCoversCapsule, 500) { const double yaw = g.range(0, 360); CHECK(horse::reach(yaw, 0) >= 34); }
//   HORSETEST_MAIN()
//
// Every property case draws from its own seed, derived from the run seed, the property name and
// the case index. A failure prints that case seed; rerun exactly that case with
//   HORSE_CASE=<hex> Tools/check <Unit>
// HORSE_SEED=<n> picks a different run seed and HORSE_CASES=<k> multiplies every case count
// (Tools/check --fuzz). Tools/check sets HORSE_UNIT so the reproduce line names the right unit.
#pragma once

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace ht
{
inline int& failures()
{
    static int n = 0;
    return n;
}

inline uint64_t mix(uint64_t x)
{
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}

inline uint64_t hashName(const char* s)
{
    uint64_t h = 1469598103934665603ull;
    for (; *s; ++s)
        h = (h ^ uint8_t(*s)) * 1099511628211ull;
    return h;
}

inline uint64_t envU64(const char* name, uint64_t fallback, int base = 10)
{
    const char* v = std::getenv(name);
    return v && *v ? std::strtoull(v, nullptr, base) : fallback;
}

inline uint64_t runSeed() { return envU64("HORSE_SEED", 1); }

// Tools/check runs a unit as N processes with HORSE_SHARD=k/N. Tests are dealt out round robin and
// property cases by index, so a shard's work never depends on N for correctness, only for speed.
inline int shardIndex()
{
    const char* v = std::getenv("HORSE_SHARD");
    return v && *v ? std::atoi(v) : 0;
}
inline int shardCount()
{
    const char* v = std::getenv("HORSE_SHARD");
    const char* slash = v ? std::strchr(v, '/') : nullptr;
    const int n = slash ? std::atoi(slash + 1) : 1;
    return n > 0 ? n : 1;
}
// Whether iteration i of a split test belongs to this shard.
inline bool mine(uint64_t i) { return int(i % uint64_t(shardCount())) == shardIndex(); }
inline uint64_t onlyCase() { return envU64("HORSE_CASE", 0, 16); }
inline int caseScale() { return int(envU64("HORSE_CASES", 1)); }
inline const char* unit()
{
    const char* u = std::getenv("HORSE_UNIT");
    return u && *u ? u : "<unit>";
}

// splitmix64: tiny, fast and identical on every compiler and platform.
struct Gen
{
    uint64_t state;
    explicit Gen(uint64_t seed) : state(seed) {}
    uint64_t next() { return mix(state += 0x9e3779b97f4a7c15ull); }
    double uniform() { return double(next() >> 11) * (1.0 / 9007199254740992.0); }
    double range(double lo, double hi) { return lo + (hi - lo) * uniform(); }
    int between(int lo, int hiInclusive) { return lo + int(next() % uint64_t(hiInclusive - lo + 1)); }
    bool chance(double p) { return uniform() < p; }
    template <class T, size_t N> const T& pick(const T (&items)[N]) { return items[next() % N]; }
    template <class V> const typename V::value_type& pick(const V& items) { return items[size_t(next() % items.size())]; }
};

// Counterexample notes for the case being run; printed only when the case fails.
inline std::string& notes()
{
    static std::string s;
    return s;
}
inline void note(const char* fmt, ...)
{
    char buf[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
    notes() += "      ";
    notes() += buf;
    notes() += '\n';
}

struct Test
{
    const char* name;
    std::function<void()> body;
    bool split; // Runs in every shard and divides its own iterations with mine().
};
inline std::vector<Test>& registry()
{
    static std::vector<Test> r;
    return r;
}
struct Register
{
    Register(const char* name, std::function<void()> body, bool split = false)
    {
        registry().push_back({name, std::move(body), split});
    }
};

inline bool quietChecks = false; // Suppresses per-check output while a property hunts for a counterexample.

inline void report(const char* file, int line, const char* what)
{
    ++failures();
    if (!quietChecks)
        std::printf("  FAILED %s:%d: %s\n", file, line, what);
    else
    {
        char buf[600];
        std::snprintf(buf, sizeof buf, "check %s:%d: %s", file, line, what);
        note("%s", buf);
    }
}

// Runs `cases` independent cases. Stops at the first failing case and prints its seed.
inline void property(const char* name, int cases, const std::function<void(Gen&)>& body)
{
    const uint64_t only = onlyCase();
    const uint64_t base = mix(runSeed() ^ hashName(name));
    const int total = cases * caseScale();
    for (int i = 0; i < total; ++i)
    {
        const uint64_t seed = mix(base + uint64_t(i));
        if (only ? seed != only : !mine(uint64_t(i)))
            continue;
        Gen g(seed);
        notes().clear();
        const int before = failures();
        quietChecks = true;
        body(g);
        quietChecks = false;
        if (failures() != before)
        {
            std::printf("  PROPERTY %s failed at case %d of %d\n%s  reproduce: HORSE_CASE=%016llx Tools/check %s\n", name, i + 1, total,
                        notes().c_str(), (unsigned long long)seed, unit());
            return;
        }
    }
}

inline int runAll()
{
    for (size_t j = 0; j < registry().size(); ++j)
    {
        const Test& t = registry()[j];
        if (!t.split && !onlyCase() && !mine(j))
            continue;
        const int before = failures();
        t.body();
        if (failures() != before && !onlyCase())
            std::printf("  in %s\n", t.name);
    }
    if (failures())
        std::printf("%d check(s) failed (seed %llu)\n", failures(), (unsigned long long)runSeed());
    else
        std::printf("all %zu tests passed (seed %llu, shard %d/%d)\n", registry().size(), (unsigned long long)runSeed(), shardIndex(),
                    shardCount());
    return failures() ? 1 : 0;
}
} // namespace ht

#define HT_CAT2(a, b) a##b
#define HT_CAT(a, b) HT_CAT2(a, b)

#define TEST(name)                                                   \
    static void name();                                              \
    static ht::Register HT_CAT(htReg_, name)(#name, name);           \
    static void name()

// Body sees `ht::Gen& g`. Use CHECK inside; the first failing case is reported with its seed.
#define PROPERTY(name, cases)                                                                          \
    static void name(ht::Gen& g);                                                                      \
    static ht::Register HT_CAT(htReg_, name)(#name, [] { ht::property(#name, cases, name); }, true);  \
    static void name([[maybe_unused]] ht::Gen& g)

// A test that runs in every shard and takes its share of iterations with ht::mine(i).
#define SPLIT_TEST(name)                                                  \
    static void name();                                                   \
    static ht::Register HT_CAT(htReg_, name)(#name, name, true);          \
    static void name()

#define CHECK(cond)                                         \
    do                                                      \
    {                                                       \
        if (!(cond))                                        \
            ht::report(__FILE__, __LINE__, #cond);          \
    } while (0)

#define CHECK_NEAR(a, b, tol)                                                                        \
    do                                                                                               \
    {                                                                                                \
        const double htA = double(a), htB = double(b);                                               \
        if (!(std::fabs(htA - htB) <= double(tol)))                                                  \
        {                                                                                            \
            char htBuf[400];                                                                         \
            std::snprintf(htBuf, sizeof htBuf, "%s ~= %s (%.6g vs %.6g, tol %g)", #a, #b, htA, htB,  \
                          double(tol));                                                              \
            ht::report(__FILE__, __LINE__, htBuf);                                                   \
        }                                                                                            \
    } while (0)

#define HORSETEST_MAIN() \
    int main() { return ht::runAll(); }
