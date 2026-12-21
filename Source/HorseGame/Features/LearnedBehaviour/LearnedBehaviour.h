#pragma once

// An evidence ledger, not a culture generator. The simulation must supply
// observations of an individual actually learning and performing an action.
// Planet's aggregate knowledge, tools and house stock are not such evidence.
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace learnedbehaviour {
using Id = std::uint64_t;

enum class Kind : unsigned { Learned = 1, Constructed = 2, Lost = 3 };
enum class Action : unsigned { BuildShelter = 1 };

struct Event {
    Kind kind = Kind::Learned;
    Action action = Action::BuildShelter;
    std::uint64_t tick = 0;
    Id population = 0, individual = 0, object = 0;
    std::int64_t cell = 0;
    double x = 0, y = 0, z = 0;
};

struct Object {
    Id id = 0, population = 0, builder = 0;
    std::int64_t cell = 0;
    double x = 0, y = 0, z = 0;
    std::uint64_t builtAt = 0, lostAt = 0;
    bool present = false;
};

class Ledger {
    std::vector<Event> events_;
    std::map<std::pair<Id, Id>, bool> learners_;
    std::map<Id, Object> objects_;

public:
    const std::vector<Event>& history() const { return events_; }
    const std::map<Id, Object>& objects() const { return objects_; }
    const Object* object(Id id) const {
        auto it = objects_.find(id);
        return it == objects_.end() ? nullptr : &it->second;
    }

    // Caller submits observations on the authoritative simulation, with stable
    // nonzero IDs. An object ID remains reserved even after its loss.
    bool record(const Event& e) {
        if (e.action != Action::BuildShelter || !e.population ||
            (!events_.empty() && e.tick < events_.back().tick) ||
            !std::isfinite(e.x) || !std::isfinite(e.y) || !std::isfinite(e.z))
            return false;
        const auto learner = std::make_pair(e.population, e.individual);
        switch (e.kind) {
        case Kind::Learned:
            if (!e.individual || e.object || learners_.count(learner)) return false;
            learners_[learner] = true;
            break;
        case Kind::Constructed:
            if (!e.individual || !e.object || !learners_.count(learner) || objects_.count(e.object)) return false;
            objects_.emplace(e.object, Object{e.object, e.population, e.individual, e.cell,
                e.x, e.y, e.z, e.tick, 0, true});
            break;
        case Kind::Lost: {
            auto it = objects_.find(e.object);
            if (!e.object || it == objects_.end() || !it->second.present ||
                it->second.population != e.population || it->second.cell != e.cell) return false;
            it->second.present = false;
            it->second.lostAt = e.tick;
            break;
        }
        default:
            return false;
        }
        events_.push_back(e);
        return true;
    }

    // Portable versioned event stream. Save both construction and loss, never
    // merely the current stock. Use max_digits10 for exact position round trips.
    std::string save() const {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out.precision(std::numeric_limits<double>::max_digits10);
        out << "LEARNED_BEHAVIOUR 1 " << events_.size() << '\n';
        for (const auto& e : events_)
            out << unsigned(e.kind) << ' ' << unsigned(e.action) << ' ' << e.tick << ' '
                << e.population << ' ' << e.individual << ' ' << e.object << ' '
                << e.cell << ' ' << e.x << ' ' << e.y << ' ' << e.z << '\n';
        return out.str();
    }

    // Validate and replay in a temporary ledger so a corrupt save changes nothing.
    bool load(const std::string& data) {
        std::istringstream in(data);
        in.imbue(std::locale::classic());
        std::string magic;
        unsigned version = 0;
        std::size_t count = 0;
        if (!(in >> magic >> version >> count) || magic != "LEARNED_BEHAVIOUR" ||
            version != 1 || count > 1000000) return false;
        Ledger restored;
        for (std::size_t i = 0; i < count; ++i) {
            Event e;
            unsigned kind = 0, action = 0;
            if (!(in >> kind >> action >> e.tick >> e.population >> e.individual >> e.object
                     >> e.cell >> e.x >> e.y >> e.z)) return false;
            e.kind = static_cast<Kind>(kind);
            e.action = static_cast<Action>(action);
            if (!restored.record(e)) return false;
        }
        in >> std::ws;
        if (!in.eof()) return false;
        *this = std::move(restored);
        return true;
    }
};
} // namespace learnedbehaviour
