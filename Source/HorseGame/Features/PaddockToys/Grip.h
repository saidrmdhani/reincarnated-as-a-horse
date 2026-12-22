#pragma once

namespace paddocktoys
{
// The spring that carries a bale at a horse's mouth, one axis at a time. Give it the distance to the
// mouth and the horse's speed relative to the bale; it returns the acceleration to add to gravity's.
// The force reaches the bale one server tick after it is worked out. Dividing by the step keeps that
// late force from overshooting further on every swing when the server ticks slowly.
inline double carry(double offset, double closing, double seconds)
{
    constexpr double Stiff = 225, Damp = 29;
    return (Stiff * offset + Damp * closing) / (1 + Damp * seconds + Stiff * seconds * seconds);
}
} // namespace paddocktoys
