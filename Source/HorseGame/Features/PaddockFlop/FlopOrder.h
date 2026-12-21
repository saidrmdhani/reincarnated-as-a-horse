#pragma once
// Which flop a stand response answers. Plain C++, so Tools/PaddockFlop/tests.cpp checks it natively.
#include <cstdint>

namespace paddockflop
{
// The posture and the stand response reach the rider separately, in either order. A response is
// stale once the rider has already seen a newer flop. The count wraps.
inline bool standIsStale(std::uint8_t seen, std::uint8_t answered)
{
    return std::int8_t(std::uint8_t(seen - answered)) > 0;
}
} // namespace paddockflop
