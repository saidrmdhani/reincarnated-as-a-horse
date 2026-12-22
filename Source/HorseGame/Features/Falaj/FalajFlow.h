#pragma once

#include <cstdint>

namespace falaj
{
enum class Outlet : std::uint8_t
{
    Grove,
    Wheel
};

struct Flow
{
    std::uint16_t groveLitresPerMinute;
    std::uint16_t wheelLitresPerMinute;

    constexpr bool powersWheel() const { return wheelLitresPerMinute != 0; }
};

// The gate sends the whole supply down one branch. Both clients can derive the
// same channel and wheel state from the server's outlet selection and supply.
constexpr Flow route(std::uint16_t supplyLitresPerMinute, Outlet outlet)
{
    if (outlet == Outlet::Wheel)
        return {0, supplyLitresPerMinute};
    return {supplyLitresPerMinute, 0};
}
} // namespace falaj
