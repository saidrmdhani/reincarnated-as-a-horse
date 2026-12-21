#pragma once
#include "PopulationHandoff.h"
#include <charconv>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <string>

namespace populationmotion {
// Membership is a catalogue of simulated representatives, not a population
// transferred from the atlas. Every member must have a successful Reserve in
// the journal before restore will publish it.
struct InitialMember {
    Id id = 0;
    int region = 0;
    double x = 0, y = 0;
};
struct InitialPopulation {
    Id id = 0;
    int origin = 0, genes = 0;
    std::vector<InitialMember> members;
};
struct Journal {
    int site = -1, targetStep = 0;
    std::vector<InitialPopulation> populations;
    std::vector<Event> events;
};
inline constexpr std::size_t kJournalMaxBytes = 4 * 1024 * 1024;
inline constexpr std::size_t kJournalMaxPopulations = 4096;
inline constexpr std::size_t kJournalMaxMembers = 65536;
inline constexpr std::size_t kJournalMaxEvents = 65536;
inline constexpr int kJournalMaxStep = 10000000;
inline constexpr int kJournalMaxAdvance = 100000;

namespace journal_detail {
template<class T> inline bool integer(std::istream& in, T& value) {
    std::string token;
    if (!(in >> token) || token.size() > 32) return false;
    const char* begin = token.data();
    const char* end = begin + token.size();
    const auto parsed = std::from_chars(begin, end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}
inline bool real(std::istream& in, double& value) {
    std::string token;
    if (!(in >> token) || token.size() > 64) return false;
    std::istringstream part(token);
    part.imbue(std::locale::classic());
    part >> value;
    return part && part.peek() == std::char_traits<char>::eof() && std::isfinite(value);
}
} // namespace journal_detail

// Syntactic/size validation is separate from restore's world, ownership and
// event validation. Failure leaves the caller's output untouched.
inline bool decodeJournal(const std::string& text, Journal& output) {
    if (text.empty() || text.size() > kJournalMaxBytes) return false;
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    std::string magic;
    int version = 0;
    Journal j;
    std::size_t populationCount = 0, eventCount = 0;
    if (!(in >> magic) || magic != "HORSE_POPULATION" || !journal_detail::integer(in, version) || version != 1 ||
        !journal_detail::integer(in, j.site) || j.site < -1 ||
        !journal_detail::integer(in, j.targetStep) || j.targetStep < 0 || j.targetStep > kJournalMaxStep ||
        !journal_detail::integer(in, populationCount) || populationCount > kJournalMaxPopulations ||
        !journal_detail::integer(in, eventCount) || eventCount > kJournalMaxEvents) return false;
    std::size_t totalMembers = 0;
    std::set<Id> populationIds, memberIds;
    for (std::size_t i = 0; i < populationCount; ++i) {
        InitialPopulation p;
        std::size_t count = 0;
        if (!journal_detail::integer(in, p.id) || !p.id || !populationIds.insert(p.id).second ||
            !journal_detail::integer(in, p.origin) || !journal_detail::integer(in, p.genes) ||
            !journal_detail::integer(in, count) || count > kJournalMaxMembers - totalMembers) return false;
        totalMembers += count;
        for (std::size_t n = 0; n < count; ++n) {
            InitialMember m;
            if (!journal_detail::integer(in, m.id) || !m.id || !memberIds.insert(m.id).second ||
                !journal_detail::integer(in, m.region) || m.region < 0 ||
                !journal_detail::real(in, m.x) || !journal_detail::real(in, m.y)) return false;
            p.members.push_back(m);
        }
        j.populations.push_back(std::move(p));
    }
    int previousStep = -1;
    std::set<Id> eventIds;
    for (std::size_t i = 0; i < eventCount; ++i) {
        Event e;
        int kind = -1;
        if (!journal_detail::integer(in, e.id) || !e.id || !eventIds.insert(e.id).second ||
            !journal_detail::integer(in, e.population) || !e.population ||
            !journal_detail::integer(in, e.individual) || !e.individual ||
            !journal_detail::integer(in, e.step) || e.step < 0 || e.step < previousStep || e.step > j.targetStep ||
            !journal_detail::integer(in, e.from) || e.from < 0 ||
            !journal_detail::integer(in, e.to) || e.to < 0 ||
            !journal_detail::real(in, e.x) || !journal_detail::real(in, e.y) ||
            !journal_detail::integer(in, kind) || kind < 0 || kind > 4) return false;
        previousStep = e.step;
        e.kind = static_cast<EventKind>(kind);
        j.events.push_back(e);
    }
    in >> std::ws;
    if (in.peek() != std::char_traits<char>::eof()) return false;
    output = std::move(j);
    return true;
}

inline bool encodeJournal(const Journal& journal, std::string& output) {
    // Bound collections before building a string. Decoder then enforces all
    // structural constraints and duplicate checks on the exact serialized data.
    if (journal.populations.size() > kJournalMaxPopulations || journal.events.size() > kJournalMaxEvents) return false;
    std::size_t members = 0;
    for (const auto& p : journal.populations) {
        if (p.members.size() > kJournalMaxMembers - members) return false;
        members += p.members.size();
    }
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<double>::max_digits10);
    out << "HORSE_POPULATION 1 " << journal.site << ' ' << journal.targetStep << ' '
        << journal.populations.size() << ' ' << journal.events.size() << '\n';
    for (const auto& p : journal.populations) {
        out << p.id << ' ' << p.origin << ' ' << p.genes << ' ' << p.members.size() << '\n';
        for (const auto& m : p.members) out << m.id << ' ' << m.region << ' ' << m.x << ' ' << m.y << '\n';
    }
    for (const auto& e : journal.events)
        out << e.id << ' ' << e.population << ' ' << e.individual << ' ' << e.step << ' ' << e.from << ' ' << e.to << ' '
            << e.x << ' ' << e.y << ' ' << static_cast<int>(e.kind) << '\n';
    const std::string text = out.str();
    Journal checked;
    if (!out || !decodeJournal(text, checked)) return false;
    output = text;
    return true;
}

// Restore from the exact baseline world used by the journal owner. Callers
// must bind that baseline (seed, topology, step, site and unrelated edits) to
// the containing atlas checkpoint; this format does not authenticate it.
inline bool restoreJournal(planet::World& world, Handoff& handoff, const Journal& journal) {
    std::string encoded;
    if (!encodeJournal(journal, encoded) || journal.targetStep < world.step ||
        journal.targetStep - world.step > kJournalMaxAdvance || journal.site >= world.size()) return false;
    Handoff initial;
    std::set<Id> members, reserved;
    for (const auto& p : journal.populations) {
        if (!initial.ledger.addPopulation(p.id, p.origin, p.genes)) return false;
        for (const auto& m : p.members) {
            if (m.region >= world.size() || !initial.ledger.addIndividual(p.id, m.id, m.region, m.x, m.y)) return false;
            members.insert(m.id);
        }
        if (!initial.ledger.setExpanded(p.id, true)) return false;
    }
    for (const auto& e : journal.events) if (e.kind == EventKind::Reserve) reserved.insert(e.individual);
    if (members != reserved) return false;
    planet::World candidate = world;
    if (!replayAtlas(candidate, initial, journal.events, journal.targetStep, journal.site)) return false;
    world = std::move(candidate);
    handoff = std::move(initial);
    return true;
}
} // namespace populationmotion
