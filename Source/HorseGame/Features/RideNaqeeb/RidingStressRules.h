#pragma once

namespace riding_probe
{
// At steady gallop the chase camera pans 60 cm along travel projected
// onto the image plane. Its distance along the optical axis stays fixed.
inline double gallopLead(double travelOnScreenAxis, bool reducedMotion)
{
    return reducedMotion ? 0. : 60. * travelOnScreenAxis;
}
}
