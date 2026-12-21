#pragma once
// Neigh: the rules of a call. Plain C++20 with no Unreal types. Tools/Neigh/tests.cpp checks them.
//
// Tap N for a short call. Hold N to draw a breath and release it for a longer, louder call. The
// server decides what each release becomes and every peer voices it from the replicated result.
// Times are server seconds, distances centimetres.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace neigh
{
inline constexpr double kTapSeconds = .25; // a press released sooner is a tap
inline constexpr double kFullBreath = 1.2; // hold this long for the loudest call
inline constexpr double kLongestHold = 3; // the horse lets the breath go on its own
inline constexpr double kServerSlack = .5; // latency the server allows on a hold
inline constexpr int kBreaths = 3; // calls that can follow each other quickly
inline constexpr double kBreathSeconds = 3; // to recover one
inline constexpr double kFreshSeconds = 1; // a peer voices only a call released this recently
inline constexpr double kServerGrace = .1; // the server's allowance for jitter on the rate limit

enum class Kind : uint8_t
{
    Solo,
    Interrupt, // a tap during someone's call cuts it short
    Harmony, // a held call released during someone's call joins it a fifth apart
};

// 0 for a tap, otherwise from .2 for a short hold to 1 for a full breath.
inline double strength(double held)
{
    if (!(held >= kTapSeconds))
        return 0;
    return .2 + .8 * std::clamp((held - kTapSeconds) / (kFullBreath - kTapSeconds), 0., 1.);
}

// Seconds a call sounds.
inline double length(double s) { return s <= 0 ? .45 : .9 + .9 * s; }
// Gain before the listener's volume, 0 to 1.
inline double loudness(double s) { return s <= 0 ? .5 : .65 + .35 * s; }
// How far away another horse can hear it.
inline double reach(double s) { return s <= 0 ? 2500 : 3500 + 4500 * s; }
// The ring that spreads on the ground when the mouth opens. Radius in cm.
inline double ring(double s) { return s <= 0 ? 150 : 260 + 440 * s; }
// Breath puffs out of the nostrils on release.
inline int puffs(double s) { return s <= 0 ? 3 : 5 + int(std::lround(7 * s)); }

// Each horse in a field has its own voice, in order of arrival.
inline double voicePitch(int voice)
{
    constexpr double pitches[] = {1, .89, 1.12, .8, 1.06, .94};
    return pitches[((voice % 6) + 6) % 6];
}

// What the horse's lungs allow. Calls recover one at a time.
struct Lungs
{
    double left = kBreaths;
    double since = 0;
    double at(double now) const { return std::min<double>(kBreaths, left + std::max(0., now - since) / kBreathSeconds); }
    void spend(double now)
    {
        left = std::max(0., at(now) - 1);
        since = now;
    }
};

// Why a breath cannot be drawn now, or null.
inline const char* drawRefusal(double now, double breath, double callEnds, bool drawing)
{
    if (drawing)
        return "already drawing breath";
    if (now < callEnds)
        return "still calling";
    if (breath < 1)
        return "out of breath";
    return nullptr;
}

// Seconds of hold the server accepts: what the rider reports, within what it could have seen.
inline double heldOnServer(double reported, double sinceDraw)
{
    if (!(reported >= 0))
        reported = 0;
    return std::min({reported, std::max(0., sinceDraw) + kServerSlack, kLongestHold});
}

// The server drops a breath held for longer than the rider could, as on lost input.
inline bool stale(double sinceDraw) { return sinceDraw > kLongestHold + kServerSlack; }

// Another horse's call as the server knows it.
struct Other
{
    int id = -1;
    double at = 0, length = 0, cutAt = -1, pitch = 1, reach = 0;
    double distance = 0;
    bool sounding(double now) const { return cutAt < 0 && now >= at && now < at + length; }
};

struct Answer
{
    Kind kind = Kind::Solo;
    int partner = -1;
    double pitch = 1, length = 0;
};

// A fifth from the partner, staying inside a horse's range.
inline double fifthFrom(double pitch) { return pitch * 1.5 <= 1.6 ? pitch * 1.5 : pitch * 2. / 3; }

// What a release becomes. A call cuts in on, or joins, the latest call it can hear.
inline Answer answer(double now, double s, double ownPitch, const std::vector<Other>& others)
{
    Answer a{Kind::Solo, -1, ownPitch, length(s)};
    const Other* heard = nullptr;
    for (const Other& o : others)
        if (o.sounding(now) && o.distance <= o.reach && (!heard || o.at > heard->at))
            heard = &o;
    if (!heard)
        return a;
    a.partner = heard->id;
    if (s <= 0)
    {
        a.kind = Kind::Interrupt;
        return a;
    }
    a.kind = Kind::Harmony;
    a.pitch = fifthFrom(heard->pitch);
    // End together, but never so short that nobody sees it.
    a.length = std::clamp(heard->at + heard->length - now, .6, length(1));
    return a;
}

// Whether a peer should voice a replicated call. A peer voices each release once, only after it
// began watching the horse and only while the call is fresh: a joining client never hears a call
// released before it arrived.
inline bool shouldVoice(bool begun, uint16_t serial, uint16_t voiced, double age)
{
    const uint16_t ahead = uint16_t(serial - voiced);
    return begun && ahead > 0 && ahead < 0x8000 && age > -kFreshSeconds && age <= kFreshSeconds;
}
} // namespace neigh
