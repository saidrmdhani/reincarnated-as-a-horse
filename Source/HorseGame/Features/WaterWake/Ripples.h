// How a stream answers what moves in it: a height field of small waves that spreads, runs with the
// current and settles. Distances are cm. Plain C++, tested by Tools/WaterWake/tests.cpp.
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace wake
{
inline constexpr int kAcross = 144, kAlong = 256; // cells across the stream and along it
inline constexpr float kCell = 6.5f;
inline constexpr float kWidth = kAcross * kCell, kLength = kAlong * kCell;
inline constexpr float kWaveSpeed = 72;    // cm/s, long ripples. Shorter ones run faster and lead.
inline constexpr float kStep = 1.f / 90;   // longest stable step, with room to spare
inline constexpr int kShore = 14, kEnd = 20; // cells that swallow waves at the sides and at the ends

// The cells ride with the water: a cell is a place on the moving surface, never on the bed. So the
// current needs no blurry advection, and a leg that stands still draws a wake downstream.
// Rows wrap around, and rows that come into reach start calm.
class Ripples
{
public:
    // left is the world x of the first column. The current runs along +y at flow cm/s.
    explicit Ripples(float leftX = 0, float flowSpeed = 0)
        : left(leftX), flow(flowSpeed), height(kAcross * kAlong), rate(height.size()), froth(height.size()),
          bend(height.size()), slow(height.size())
    {
        for (int i = 0; i < kAcross; ++i)
            shore[i] = calm(std::min(i, kAcross - 1 - i), kShore);
    }

    float left, flow;
    double drift = 0;  // how far the water has run
    double middle = 0; // world y at the centre of the patch

    bool still() const { return !awake; }
    const std::vector<float>& heights() const { return height; }
    const std::vector<float>& foam() const { return froth; }

    bool covers(double x, double y, double margin = 0) const
    {
        return x > left + margin && x < left + kWidth - margin && std::abs(y - middle) < kLength / 2 - kCell - margin;
    }

    float at(double x, double y) const { return sample(height, x, y); }
    float foamAt(double x, double y) const { return sample(froth, x, y); }

    // Something of this radius goes into the surface: water sinks where it struck and rises around it.
    // The volume stays the same, so the stream never fills or drains.
    void strike(double x, double y, float radius, float depth)
    {
        stamp(x, y, radius, [&](float s, float, float) { return -depth * (1 - s) * std::exp(-s); }, height);
    }

    // Broken water, white until its bubbles rise out.
    void whiten(double x, double y, float radius, float amount)
    {
        stamp(x, y, radius, [&](float s, float, float) { return amount * std::exp(-s); }, froth);
    }

    // A leg crosses the water from one place to the next in dt. It heaps water before it and leaves
    // a hollow behind, by how fast the water passes it.
    void wade(double x0, double y0, double x1, double y1, float radius, float dt)
    {
        if (dt <= 0)
            return;
        const float u = float(x1 - x0) / dt, v = float(y1 - y0) / dt - flow;
        const float speed = std::sqrt(u * u + v * v);
        if (speed < 5)
            return;
        const float push = std::min(speed, 700.f) / speed * dt * .32f;
        const int parts = std::max(1, int(std::ceil(std::hypot(x1 - x0, y1 - y0) / kCell)));
        for (int k = 1; k <= parts; ++k)
        {
            const double t = double(k) / parts;
            stamp(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, radius,
                  [&](float s, float dx, float dy) { return (dx * u + dy * v) * push / parts * std::exp(-s); }, height);
        }
    }

    // Moves the clock on, with the patch centred on this world y.
    void step(float dt, double centre)
    {
        if (!(dt > 0))
            return;
        // After a long hitch the water has moved on and settled.
        if (dt > .5f || std::abs(centre - middle) > kLength)
            clear();
        const long before = first();
        drift += flow * dt;
        middle = centre;
        const long now = first();
        for (long r = std::max(before, now - kAlong) ; r < now; ++r)
            wipe(wrap(r));
        for (long r = std::min(before, now + kAlong) - 1; r >= now; --r)
            wipe(wrap(r));
        if (!awake || dt > .5f)
            return;
        const int parts = std::max(1, int(std::ceil(dt / kStep)));
        for (int k = 0; k < parts; ++k)
            advance(dt / parts);
        // Look now and then whether it has settled.
        if (++looked % 32 == 0 && *std::max_element(height.begin(), height.end()) < .004f &&
            *std::max_element(froth.begin(), froth.end()) < .01f)
            clear();
    }

    void clear()
    {
        for (auto* field : {&height, &rate, &froth})
            std::fill(field->begin(), field->end(), 0.f);
        awake = false;
    }

private:
    static float calm(int cells, int band)
    {
        const float t = std::clamp(1 - float(cells) / band, 0.f, 1.f);
        return t * t;
    }
    static int wrap(long r) { return int(((r % kAlong) + kAlong) % kAlong); }
    long cellOf(double y) const { return long(std::floor((y - drift) / kCell)); }
    long first() const { return cellOf(middle) - kAlong / 2; }

    void wipe(int r)
    {
        for (auto* field : {&height, &rate, &froth})
            std::fill_n(field->begin() + r * kAcross, kAcross, 0.f);
    }

    float sample(const std::vector<float>& field, double x, double y) const
    {
        if (!covers(x, y, kCell))
            return 0;
        const double cx = (x - left) / kCell - .5, cy = (y - drift) / kCell - .5;
        const long i = long(std::floor(cx)), r = long(std::floor(cy));
        const float a = float(cx - i), b = float(cy - r);
        const float* p = &field[wrap(r) * kAcross + i];
        const float* q = &field[wrap(r + 1) * kAcross + i];
        return (p[0] * (1 - a) + p[1] * a) * (1 - b) + (q[0] * (1 - a) + q[1] * a) * b;
    }

    template <class F>
    void stamp(double x, double y, float radius, F&& shape, std::vector<float>& field)
    {
        const float wide = std::max(radius, 1.3f * kCell);
        if (!covers(x, y, 2.6 * wide))
            return;
        const double cx = (x - left) / kCell - .5, cy = (y - drift) / kCell - .5;
        const int n = int(std::ceil(2.6f * wide / kCell));
        for (long r = long(std::floor(cy)) - n + 1; r <= long(std::floor(cy)) + n; ++r)
            for (long i = long(std::floor(cx)) - n + 1; i <= long(std::floor(cx)) + n; ++i)
            {
                const float dx = float(i - cx) * kCell / wide, dy = float(r - cy) * kCell / wide;
                const float s = dx * dx + dy * dy;
                float& cell = field[wrap(r) * kAcross + i];
                cell = std::clamp(cell + shape(s, dx, dy), -9.f, 9.f);
            }
        awake = true;
    }

    void advance(float dt)
    {
        // Tension stiffens short waves, which then run ahead: one hoof sends a train of rings.
        constexpr float kGrid = 1 / (kCell * kCell);
        constexpr float kPull = kWaveSpeed * kWaveSpeed * kGrid, kTension = kPull * .8f, kThick = 16 * kGrid;
        laplace(height, bend);
        laplace(rate, slow);
        const float keep = std::exp(-.75f * dt), fade = std::exp(-.55f * dt);
        const long top = first();
        for (int k = 0; k < kAlong; ++k)
        {
            const int r = wrap(top + k);
            const float ends = calm(std::min(k, kAlong - 1 - k), kEnd);
            const float* __restrict b = &bend[r * kAcross];
            const float* __restrict up = &bend[wrap(r - 1) * kAcross];
            const float* __restrict down = &bend[wrap(r + 1) * kAcross];
            const float* __restrict s = &slow[r * kAcross];
            const float* __restrict side = shore;
            float* __restrict v = &rate[r * kAcross];
            float* __restrict h = &height[r * kAcross];
            float* __restrict f = &froth[r * kAcross];
            const float gone = fade / (1 + ends * 6 * dt);
            for (int i = 1; i < kAcross - 1; ++i)
            {
                const float stiff = b[i - 1] + b[i + 1] + up[i] + down[i] - 4 * b[i];
                const float edge = side[i] + ends;
                v[i] = (v[i] + dt * (kPull * b[i] - kTension * stiff + kThick * s[i])) * keep / (1 + edge * 30 * dt);
                h[i] = (h[i] + dt * v[i]) / (1 + edge * 12 * dt);
                f[i] = (f[i] < 1 ? f[i] : 1) * gone;
            }
        }
    }

    void laplace(const std::vector<float>& from, std::vector<float>& to) const
    {
        for (int r = 0; r < kAlong; ++r)
        {
            const float* __restrict a = &from[r * kAcross];
            const float* __restrict up = &from[wrap(r - 1) * kAcross];
            const float* __restrict down = &from[wrap(r + 1) * kAcross];
            float* __restrict out = &to[r * kAcross];
            for (int i = 1; i < kAcross - 1; ++i)
                out[i] = a[i - 1] + a[i + 1] + up[i] + down[i] - 4 * a[i];
        }
    }

    std::vector<float> height, rate, froth, bend, slow;
    float shore[kAcross]{};
    bool awake = false;
    unsigned looked = 0;
};

// One thrown drop. It streaks along its path, and gives its ring to the stream where it falls.
struct Drop
{
    float x = 0, y = 0, z = 0, vx = 0, vy = 0, vz = 0;
    float size = 0; // 1 is a drop about 7 cm long. 0 is spent.
    float age = 0;

    // Returns true at the moment it falls through the surface.
    bool fly(float dt, float surface)
    {
        // Air holds small drops back more.
        const float held = std::exp(-dt * .9f / std::max(size, .25f));
        const float was = z;
        x += vx * dt;
        y += vy * dt;
        z += vz * dt - 490 * dt * dt;
        vx *= held;
        vy *= held;
        vz = (vz - 980 * dt) * (vz < 0 ? 1 : held);
        age += dt;
        return z <= surface && (was > surface || vz < 0);
    }
};

// How much water a hoof throws as it breaks the surface, 0 for one eased in and 1 for a gallop stride.
inline float splash(float fall, float forward)
{
    return std::clamp((fall - 45) / 380, 0.f, 1.4f) * .6f + std::clamp((forward - 90) / 900, 0.f, 1.f) * .7f;
}

// How much water a hoof drives up when it meets the bed this deep. landed is 1 for a gallop stride.
inline float gush(float landed, float deep)
{
    return std::clamp(landed, 0.f, 1.4f) * 1.1f * std::clamp(deep / 12, 0.f, 1.f) * std::exp(-std::max(deep, 0.f) / 90);
}
} // namespace wake
