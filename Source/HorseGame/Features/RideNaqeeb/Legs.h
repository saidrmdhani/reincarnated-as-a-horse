#pragma once
// Keeps Naqeeb's hooves on the ground, in plain C++. A planted hoof stays where it landed in the world
// while the body moves over it.
//
// Stride  At a steady pace the clip sets the rhythm. A hoof is locked while the clip has it on the ground.
// Stop    The hooves brace: the forelegs reach and pedal, the hind legs come under the belly and slide.
// Stand   Each hoof holds until its leg would rather be elsewhere, then it steps. The last small steps
//         after a stop and the shuffle of a horse turning on the spot both come from that one rule.
#include "Features/RideNaqeeb/Body.h"

namespace ride
{
// From component space to the world.
struct Frame
{
    Vec at;
    Quat turn;
    Vec scale{1, 1, 1};

    Vec out(Vec p) const { return at + turn.turn({p.x * scale.x, p.y * scale.y, p.z * scale.z}); }
    Vec in(Vec p) const
    {
        const Vec v = turn.inverse().turn(p - at);
        return {v.x / scale.x, v.y / scale.y, v.z / scale.z};
    }
};

// A piece of ground near a hoof, in the world.
struct Ground
{
    Vec at, normal{0, 0, 1};
    bool known = false;

    double height(Vec p) const { return at.z - (normal.x * (p.x - at.x) + normal.y * (p.y - at.y)) / normal.z; }
};

enum Leg : int { ForeL, ForeR, HindL, HindR, kLegs };

// A leg folds at three joints in fixed proportion and aims from the first bone.
struct Limb
{
    int base, bend[3], pastern, hoof;
    double share[3];
    Vec toe;           // from the hoof joint to the toe at rest
    double reach[2];   // how far ahead and behind the toe may stand, component x
};
inline constexpr Limb kLimb[kLegs] = {
    {ScapulaL, {UpperArmL, ForearmL, CannonFL}, PasternFL, HoofFL, {-1, 1, -.35}, {-8.89, 0, -7.55}, {-140, -18}},
    {ScapulaR, {UpperArmR, ForearmR, CannonFR}, PasternFR, HoofFR, {-1, 1, -.35}, {-9.77, 0, -8.44}, {-140, -18}},
    {ThighL, {GaskinL, CannonHL, CannonHL}, PasternHL, HoofHL, {-1, 1, 0}, {-7.56, 0, -7.11}, {-2, 128}},
    {ThighR, {GaskinR, CannonHR, CannonHR}, PasternHR, HoofHR, {-1, 1, 0}, {-9.33, 0, -7.11}, {-2, 128}}};
// Height of the toe joint above the ground when the hoof stands flat.
inline constexpr double kSole = 1.78;

inline Vec toeOf(const Pose& p, int leg) { return p.at[kLimb[leg].hoof] + p.turn[kLimb[leg].hoof].turn(kLimb[leg].toe); }

struct Footing
{
    double dt = 0;
    Frame frame;
    Vec velocity;          // world, cm/s
    double yawRate = 0;    // degrees per second, positive right
    double stopping = 0;   // cm still to travel once the horse brakes
    bool stride = false;   // the clip sets the rhythm
    bool air = false;
    double clipSpeed = 0;  // how fast the clip's planted hooves travel back, cm/s
    double stance = .2;    // seconds the clip keeps a hoof down
    bool lent = false;     // another slice poses the legs
    double deep = 0;       // cm of water or snow the legs wade through
    std::array<Ground, kLegs> ground{};
};

// What a hoof is doing, for the ground it touches.
struct Hoof
{
    Vec at;            // world, under the toe
    Vec next;          // world, where to look for ground
    bool planted = false;
    double slip = 0;   // cm/s it slides while planted
    double landed = 0; // how hard it last came down: 1 is a gallop stride
    int steps = 0;     // times it has come down
};

class Legs
{
public:
    std::array<Hoof, kLegs> hooves{};

    void reset() { *this = {}; }

    // Settles the posed body onto its hooves. `clip` is the pose before the body moved.
    void stand(Pose& body, const Pose& clip, const Pose& rest, const Carriage& c, const Footing& f)
    {
        const double dt = f.dt, theirs = f.lent ? 1 : 0;
        const Quat home = f.frame.turn.inverse();
        for (int i = 0; i < kLegs; ++i)
        {
            const Vec up = f.ground[i].known ? unit(home.turn(f.ground[i].normal)) : kUp;
            feet[i].up = feet[i].up + (up - feet[i].up) * (1 - std::exp(-16 * dt));
        }
        lent += (theirs - lent) * (1 - std::exp(-30 * dt));
        if (!ready || std::fabs(theirs - lent) < .002)
            lent = theirs;

        std::array<Goal, kLegs> goals;
        if (lent < 1)
            plan(goals, clip, rest, c, f);
        if (lent > 0)
            for (int i = 0; i < kLegs; ++i)
            {
                const Goal other = borrow(i, clip, f);
                Goal& g = goals[i];
                if (lent >= 1)
                {
                    g = other;
                    follow(i, g, f);
                    continue;
                }
                // A hoof that stands elsewhere than the new pose wants it lifts across. It never skids there.
                const double lift = std::min(7., 2 * flat(g.toe - other.toe)) * 4 * lent * (1 - lent);
                g.toe = mix(g.toe, other.toe, lent) + kUp * lift;
                g.hoof = blend(g.hoof, other.hoof, lent);
                g.pastern = blend(g.pastern, other.pastern, lent);
                g.load = mix(g.load, other.load, lent);
            }
        ready = true;

        weight += ((f.air ? 0 : 1) - weight) * (1 - std::exp(-dt * (f.air ? 14 : 30)));
        if (weight < .002)
        {
            weight = 0;
            dropFore = dropHind = {};
            return;
        }
        reach(body, goals, dt);
    }

private:
    struct Goal
    {
        Vec toe;
        Quat pastern, hoof;
        double load = 0; // 1 carries weight
        bool posed = false; // the leg stays as another slice posed it
    };
    struct Foot
    {
        bool planted = false, stepping = false;
        bool spent = false; // the leg can no longer reach its hoof behind the horse
        bool pulled = false; // the leg is out straight and starts to drag its hoof
        Vec spot;    // world, where the toe stands or steps from
        Vec offset;  // component, from the clip's toe during a stride's swing
        Vec toe;     // component, where the toe is now
        double held = 0, length = .2, lift = 8, level = 1, tilt = 0;
        Vec up{0, 0, 1};
    };

    static Vec cap(Vec v, double most)
    {
        const double l = flat(v);
        return l > most ? v * (most / l) : v;
    }

    void plan(std::array<Goal, kLegs>& goals, const Pose& clip, const Pose& rest, const Carriage& c, const Footing& f)
    {
        const double dt = f.dt, omega = f.yawRate * kPi / 180;
        const Quat home = f.frame.turn.inverse();
        const Vec v = home.turn(f.velocity); // component axes
        const double speed = flat(v), pace = std::clamp(speed / horse::speed(horse::Gait::Gallop), 0., 1.);
        const Quat lag[2] = {about(kUp, c.chest), about(kUp, c.hips)};
        const bool stride = f.stride || f.air;
        const double toStop = c.braking && speed > 1 ? 2 * f.stopping / speed : 1e3;
        settled = speed < 6 && std::fabs(f.yawRate) < 12 ? settled + dt : 0;

        int swinging = 0;
        for (const Foot& foot : feet)
            swinging += foot.stepping;

        // Ground speed of a hoof that slides while the haunches sit on it.
        const double slide = c.braking ? smooth(.12, .45, c.sit) * smooth(70, 230, speed) : 0;

        int choice = -1;
        double worst = 1;
        Vec aims[kLegs];
        for (int i = 0; i < kLegs; ++i)
        {
            Foot& foot = feet[i];
            const Limb& limb = kLimb[i];
            const bool hindLeg = i >= HindL;
            const Quat turned = lag[hindLeg];
            const Vec clipToe = turned.turn(toeOf(clip, i));
            hooves[i].slip = 0;
            foot.held += dt;

            // How the world moves past a point that stands still on it, seen from the body.
            const Vec toeNow = foot.planted ? f.frame.in(foot.spot) : ready ? foot.toe : clipToe;
            const Vec past = v * -1 - cross({0, 0, omega}, {toeNow.x, toeNow.y, 0});

            if (!ready)
            {
                foot.toe = clipToe;
                foot.offset = {};
            }
            if (stride)
            {
                if (foot.stepping)
                {
                    foot.stepping = false;
                    foot.offset = foot.toe - Vec{clipToe.x, clipToe.y, clipToe.z + floor(f, i, foot.toe)};
                    foot.held = 0;
                }
                const bool contact = !f.air && clipToe.z < (foot.planted ? 4.6 : 3.1);
                Vec lead = cap((past - Vec{f.clipSpeed, 0, 0}) * (-.5 * f.stance), 32);
                lead.z = 0;
                if (foot.planted)
                {
                    foot.toe = f.frame.in(foot.spot);
                    const Vec error = foot.toe - clipToe;
                    if (!contact || foot.spent || foot.toe.x > limb.reach[1] + 5 || flat(error) > 33 + 14 * pace)
                    {
                        foot.planted = false;
                        foot.offset = {error.x, error.y, foot.toe.z - floor(f, i, foot.toe) - clipToe.z};
                        foot.held = 0;
                        foot.lift = contact ? 7 : 0;
                    }
                }
                if (!foot.planted)
                {
                    const double ease = std::exp(-15 * dt);
                    foot.offset = lead + (foot.offset - lead) * ease;
                    Vec p = clipToe + foot.offset;
                    const double low = f.air ? 0 : floor(f, i, p);
                    p.z = clipToe.z + foot.offset.z + low + foot.lift * std::sin(kPi * std::min(foot.held / .16, 1.));
                    // Water and snow drag at a leg, so the horse picks its hooves up and over.
                    p.z += .55 * f.deep * smooth(4.6, 11, clipToe.z);
                    p.z = std::max(p.z, low + (f.air ? -1e3 : kSole));
                    foot.toe = p;
                    if (contact && foot.held > (foot.lift > 0 ? .12 : 0) && foot.offset.z < 2.5 && flat(foot.offset - lead) < 14)
                    {
                        foot.toe.z = low + kSole;
                        plant(i, foot, f, .35 + .65 * pace);
                    }
                }
                foot.level += (0 - foot.level) * (1 - std::exp(-14 * dt));
                foot.tilt = 0;
                continue;
            }

            if (!foot.planted && !foot.stepping)
            {
                begin(foot, f, .15, std::max(3., foot.toe.z * .35));
                ++swinging;
            }
            foot.level += (1 - foot.level) * (1 - std::exp(-12 * dt));

            // Where this leg would like to stand once its hoof is down.
            const double share = hindLeg ? .60 : .17;
            Vec want = rest.at[limb.hoof] + limb.toe;
            const double brace = c.braking ? std::min(1., c.sit) * smooth(20, 200, speed) : 0;
            want.x += brace * (hindLeg ? (i == HindL ? -58 : -14) : (i == ForeL ? -44 : -28));
            const int side = i % 2 ? 1 : -1;
            const double idle = hindLeg ? std::max(0., c.restHind * side) : 0;
            want.x -= 7 * idle;
            want = turned.turn(want);
            want.y += .5 * c.sway;
            const Vec drift = past * (1 - slide * share);
            Vec aim = want - cap(drift * std::min(.5 * toStop, .125), c.braking ? 42 : 30);
            aim.x = std::clamp(aim.x, limb.reach[0], limb.reach[1]);
            aim.y = std::clamp(aim.y, want.y - 26, want.y + 26);
            aim.z = 0;
            aims[i] = aim;

            if (foot.planted)
            {
                if (slide > 0)
                {
                    foot.spot = foot.spot + f.velocity * (slide * share * dt);
                    hooves[i].slip = speed * slide * share;
                }
                Vec p = f.frame.in(foot.spot);
                p.z = floor(f, i, p) + kSole;
                foot.spot = f.frame.out(p);
                foot.toe = p;

                // How far from ideal a hoof may stand before the leg would rather step.
                const double fast = flat(drift), activity = std::max(smooth(0, 160, speed), smooth(8, 130, std::fabs(f.yawRate)));
                const Vec way = fast > 1 ? drift * (1 / fast) : Vec{1, 0, 0};
                const double room = 1 / std::hypot(way.x / 92, way.y / 54);
                const double most = std::min(mix(9 + 5 * std::min(1., c.calm), 30, activity) + .13 * fast, room);
                // A leg pulled out straight drags its hoof, so it steps now. In a spin both forelegs come round together.
                const double score = std::max(flat(p - aim) / most, foot.pulled ? 1.6 : 0.);
                const int pair = i ^ 1;
                const int crowd = activity > .3 ? 2 : 1;
                const bool free = !feet[pair].stepping || (score > 1.5 && (activity > .3 || foot.pulled) && feet[pair].held > (foot.pulled ? .03 : .06));
                const double wait = activity > .3 || foot.pulled ? .05 : .16 + .06 * (i * 7 % 4);
                if (score > worst && free && swinging < (foot.pulled ? 3 : crowd) && foot.held > wait && (activity > .3 || foot.pulled || settled > .05))
                {
                    worst = score;
                    choice = i;
                }
                if (choice < 0 && c.paw * side > .02 && !hindLeg && swinging == 0 && foot.held > 1)
                {
                    begin(foot, f, .5, 17);
                    foot.stepping = true;
                    ++swinging;
                }
            }
        }

        if (choice >= 0)
        {
            const double busy = std::max(smooth(0, 260, flat(v)), smooth(20, 260, std::fabs(f.yawRate)));
            begin(feet[choice], f, mix(.29, .125, busy), mix(5.5, 11, busy) + .3 * f.deep);
        }

        for (int i = 0; i < kLegs; ++i)
        {
            Foot& foot = feet[i];
            const Limb& limb = kLimb[i];
            const Ground& ground = f.ground[i];
            if (foot.stepping)
            {
                const double left = std::max(0., foot.length - foot.held);
                const double carry = toStop < 1e2 ? left * std::max(0., 1 - left / std::max(toStop, 1e-3) * .5) : left;
                // Keep aiming at where the body will be when the hoof comes down.
                const Vec there = f.frame.at + f.velocity * carry +
                                  (f.frame.turn * about(kUp, f.yawRate * left)).turn({aims[i].x * f.frame.scale.x, aims[i].y * f.frame.scale.y, 0});
                const double t = std::min(1., foot.held / foot.length), s = smooth(t);
                const double from = foot.spot.z, to = (ground.known ? ground.height(there) : f.frame.at.z) + kSole * f.frame.scale.z;
                Vec p = mix(foot.spot, there, s);
                p.z = mix(from, to, s) + foot.lift * 4 * t * (1 - t);
                foot.toe = f.frame.in(p);
                foot.tilt = -26 * std::sin(kPi * t) * std::min(1., foot.lift / 9) * (1 - .4 * t);
                if (t >= 1)
                {
                    foot.toe = f.frame.in(p);
                    plant(i, foot, f, std::clamp(.12 + foot.lift / 30 + pace * .5, 0., 1.));
                }
            }
            else if (!stride)
                foot.tilt *= std::exp(-30 * dt);

            const Quat lie = between(kUp, unit(foot.up)), turned = lag[i >= HindL];
            const double idle = i >= HindL && foot.planted && !stride ? std::max(0., c.restHind * (i % 2 ? 1 : -1)) : 0;
            const Quat flatHoof = about(kLeft, foot.tilt - 34 * idle), flatPastern = about(kLeft, foot.tilt * .5 + 20 * idle);
            Goal& g = goals[i];
            g.toe = foot.toe;
            g.hoof = lie * turned * blend(clip.turn[limb.hoof], flatHoof, foot.level);
            g.pastern = lie * turned * blend(clip.turn[limb.pastern], flatPastern, foot.level);
            g.load = foot.planted ? 1 : std::clamp(1 - (foot.toe.z - kSole) / 12, 0., 1.);

            Hoof& h = hooves[i];
            h.planted = foot.planted;
            h.at = f.frame.out({foot.toe.x, foot.toe.y, foot.toe.z - kSole});
            h.next = h.at + (foot.planted ? Vec{} : f.velocity * .02);
        }
    }

    // Where another slice puts a hoof. It poses the horse on flat ground, so a standing hoof still has to find the real one.
    Goal borrow(int i, const Pose& clip, const Footing& f) const
    {
        const Limb& limb = kLimb[i];
        Goal g;
        g.toe = toeOf(clip, i);
        const double low = std::clamp(1 - (g.toe.z - kSole) / 12, 0., 1.), flatly = smooth(.7, .95, clip.turn[limb.hoof].turn(kUp).z);
        g.load = low * flatly;
        g.posed = g.load <= 0;
        const Quat lie = blend({}, between(kUp, unit(feet[i].up)), g.load);
        g.hoof = lie * clip.turn[limb.hoof];
        g.pastern = lie * clip.turn[limb.pastern];
        g.toe.z += g.load * floor(f, i, g.toe);
        return g;
    }

    // The horse's own footing keeps up with a borrowed leg, so the hoof stays there once the other slice lets go.
    void follow(int i, const Goal& g, const Footing& f)
    {
        const bool stood = feet[i].planted;
        const Vec up = feet[i].up;
        const double high = g.toe.z - floor(f, i, g.toe);
        Foot& foot = feet[i] = {};
        foot.up = up;
        foot.level = 0;
        foot.toe = g.toe;
        foot.spot = f.frame.out(g.toe);
        foot.planted = !f.air && high < (stood ? 4.6 : 3.1);
        Hoof& h = hooves[i];
        if (foot.planted && !stood)
        {
            h.landed = .35 + .65 * std::min(1., flat(f.velocity) / horse::speed(horse::Gait::Gallop));
            ++h.steps;
        }
        h.planted = foot.planted;
        h.slip = 0;
        h.at = f.frame.out({foot.toe.x, foot.toe.y, foot.toe.z - kSole});
        h.next = h.at + (foot.planted ? Vec{} : f.velocity * .02);
        settled = 0;
    }

    // Height of the ground under a point near a hoof, in component space.
    static double floor(const Footing& f, int i, Vec p)
    {
        if (!f.ground[i].known)
            return 0;
        Vec at = f.frame.out(p);
        at.z = f.ground[i].height(at);
        return f.frame.in(at).z;
    }

    void begin(Foot& foot, const Footing& f, double length, double lift)
    {
        foot.spot = f.frame.out(foot.toe);
        foot.planted = false;
        foot.stepping = true;
        foot.held = 0;
        foot.length = length;
        foot.lift = lift;
    }

    void plant(int i, Foot& foot, const Footing& f, double strength)
    {
        foot.spot = f.frame.out(foot.toe);
        foot.planted = true;
        foot.stepping = false;
        foot.spent = foot.pulled = false;
        foot.held = 0;
        foot.lift = 0;
        foot.offset = {};
        hooves[i].landed = strength;
        ++hooves[i].steps;
    }

    // Where the fetlock ends up from the first joint when a leg folds by this many degrees.
    static Vec folded(const Pose& p, const Limb& limb, double fold)
    {
        const Vec side = p.turn[limb.base].turn(kLeft);
        Vec at = p.at[limb.base];
        Quat q;
        int from = limb.base;
        for (int j = 0; j < 3; ++j)
        {
            if (limb.bend[j] == from)
                break;
            at = at + q.turn(p.at[limb.bend[j]] - p.at[from]);
            q = about(side, fold * limb.share[j]) * q;
            from = limb.bend[j];
        }
        return at + q.turn(p.at[limb.pastern] - p.at[from]) - p.at[limb.base];
    }

    void reach(Pose& p, std::array<Goal, kLegs>& goals, double dt)
    {
        Vec fetlock[kLegs];
        double longest[kLegs], straight[kLegs], need[2] = {0, 0};
        for (int i = 0; i < kLegs; ++i)
        {
            const Limb& limb = kLimb[i];
            Goal& g = goals[i];
            // Hand the leg back to the clip as the weight fades.
            if (weight < 1)
            {
                g.toe = mix(toeOf(p, i), g.toe, weight);
                g.hoof = blend(p.turn[limb.hoof], g.hoof, weight);
                g.pastern = blend(p.turn[limb.pastern], g.pastern, weight);
            }
            // The rest joints are part of the turns, so a bone's own length runs from joint to joint now.
            const Vec cannon = p.turn[limb.hoof].inverse().turn(toeOf(p, i) - p.at[limb.hoof]);
            const Vec bone = p.turn[limb.pastern].inverse().turn(p.at[limb.hoof] - p.at[limb.pastern]);
            fetlock[i] = g.toe - g.hoof.turn(cannon) - g.pastern.turn(bone);

            double best = length(folded(p, limb, 0));
            straight[i] = 0;
            for (double fold = -5; fold >= -60; fold -= 5)
            {
                const double l = length(folded(p, limb, fold));
                if (l <= best)
                    break;
                best = l;
                straight[i] = fold;
            }
            longest[i] = best - .15;
            const Vec d = p.at[limb.base] - fetlock[i];
            const double across = flat(d), high = std::sqrt(std::max(0., longest[i] * longest[i] - across * across));
            const double over = std::clamp((d.z - high) * g.load * weight, 0., 15.);
            need[i >= HindL] = std::max(need[i >= HindL], over);
        }
        // The body sinks to let a planted leg reach, and rises again more slowly.
        dropFore.step(dt, need[0], need[0] > dropFore.x ? 42 : 11, .95);
        dropHind.step(dt, need[1], need[1] > dropHind.x ? 42 : 11, .95);
        const double fore = std::max(0., dropFore.x), hind = std::max(0., dropHind.x);
        if (fore + hind > .01)
        {
            p.shift(Pelvis, {0, 0, -hind});
            const double nod = std::asin(std::clamp((hind - fore) / 109, -.3, .3)) * 180 / kPi;
            p.rotate(Pelvis, about(kLeft, nod));
            p.rotate(Neck, about(kLeft, -.7 * nod));
        }

        for (int i = 0; i < kLegs; ++i)
        {
            const Limb& limb = kLimb[i];
            const Goal& g = goals[i];
            if (g.posed)
                continue;
            const Vec to = fetlock[i] - p.at[limb.base];
            const double wanted = length(to);
            feet[i].pulled = wanted > longest[i];
            feet[i].spent = wanted > longest[i] + .8 && g.toe.x > kLimb[i].reach[1] - 25;
            double lo = straight[i], hi = 85;
            if (wanted >= longest[i])
                hi = lo;
            for (int k = 0; k < 14 && hi > lo; ++k)
            {
                const double mid = (lo + hi) * .5;
                (length(folded(p, limb, mid)) > wanted ? lo : hi) = mid;
            }
            const double fold = (lo + hi) * .5;
            const Vec side = p.turn[limb.base].turn(kLeft);
            int from = limb.base;
            for (int j = 0; j < 3 && limb.bend[j] != from; ++j)
            {
                p.rotate(limb.bend[j], about(side, fold * limb.share[j]));
                from = limb.bend[j];
            }
            p.rotate(limb.base, between(p.at[limb.pastern] - p.at[limb.base], to));
            p.rotate(limb.pastern, g.pastern * p.turn[limb.pastern].inverse());
            p.rotate(limb.hoof, g.hoof * p.turn[limb.hoof].inverse());
        }
    }

    std::array<Foot, kLegs> feet{};
    Spring dropFore, dropHind;
    double weight = 0, settled = 0;
    double lent = 0; // 1 while another slice poses the legs
    bool ready = false;
};
} // namespace ride
