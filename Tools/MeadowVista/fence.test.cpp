// The fence stop the probe expects, against the body RidingMovement sweeps.
//   Tools/check MeadowVista/fence
#include "horsetest.h"

#include "Features/MeadowVista/Vista.h"

// #76: the probe expected the capsule to touch the fence and failed a correct stop by 122 cm.
// For any heading, the expected stop leaves the body's furthest corner exactly on the fence face.
PROPERTY(fenceStopPutsTheBodyOnTheFace, 2000)
{
    const double fenceX = g.range(-5000, 5000), yaw = g.range(-60, 60) * 3.14159265358979 / 180;
    const double fx = std::cos(yaw), fy = std::sin(yaw); // forward; right is (-fy, fx)
    const double stop = vista::fenceStopX(fenceX, fx, -fy);
    double front = -1e9;
    for (const horse::BodyPart& p : horse::kBody)
        for (int sx : {-1, 1})
            for (int sy : {-1, 1})
                front = std::max(front, stop + sx * p.ex * fx - sy * p.ey * fy);
    ht::note("fence %.2f yaw %.3f rad stop %.3f front %.3f", fenceX, yaw, stop, front);
    CHECK_NEAR(front, fenceX - vista::kFenceThickness / 2, 1e-6);
}

TEST(headOnStopIsTheTorsoLength)
{
    CHECK_NEAR(vista::fenceStopX(1000, 1, 0), 1000 - vista::kFenceThickness / 2 - horse::headOnReach(), 1e-9);
}

HORSETEST_MAIN()
