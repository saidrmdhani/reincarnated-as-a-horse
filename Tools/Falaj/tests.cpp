#include "horsetest.h"

#include "Features/Falaj/FalajFlow.h"

#include <limits>

TEST(wheelStopsWhenTheSupplyRunsDry)
{
    CHECK(!falaj::route(0, falaj::Outlet::Wheel).powersWheel());
}

PROPERTY(gateConservesSupplyAndPowersOnlyTheSelectedOutlet, 500)
{
    const auto supply = static_cast<std::uint16_t>(g.next() & std::numeric_limits<std::uint16_t>::max());
    const auto toGrove = falaj::route(supply, falaj::Outlet::Grove);
    CHECK(toGrove.groveLitresPerMinute == supply);
    CHECK(toGrove.wheelLitresPerMinute == 0);
    CHECK(!toGrove.powersWheel());

    const auto toWheel = falaj::route(supply, falaj::Outlet::Wheel);
    CHECK(toWheel.groveLitresPerMinute == 0);
    CHECK(toWheel.wheelLitresPerMinute == supply);
    CHECK(toWheel.powersWheel() == (supply != 0));
}

HORSETEST_MAIN()
