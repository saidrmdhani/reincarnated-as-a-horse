// The order of flops and stand responses, checked natively.
//   Tools/check PaddockFlop
#include "horsetest.h"

#include "Features/PaddockFlop/FlopOrder.h"

#include <cstdint>
#include <deque>

// The server flops and stands while the posture and the stand responses travel separately. Responses
// keep their own order but can arrive long before or after the posture that belongs with them.
PROPERTY(lateStandNeverMovesANewerFlop, 500)
{
    struct Response
    {
        int flop;
        std::uint8_t count;
    };
    std::deque<Response> travelling;
    std::uint8_t count = std::uint8_t(g.next()), seenCount = count;
    int flop = 0, seenFlop = 0;
    int body = 0; // the flop whose place the rider's horse is in
    bool down = false, seenDown = false;
    for (int step = 0; step < 120; ++step)
    {
        if (g.chance(.4))
        {
            down = !down;
            if (down)
                ++flop, ++count;
            else
                travelling.push_back({flop, count});
        }
        if (g.chance(.3))
        {
            seenFlop = flop, seenCount = count, seenDown = down;
            if (seenDown)
                body = flop; // a fallen rider follows the server's position
        }
        if (!travelling.empty() && g.chance(.3))
        {
            const Response r = travelling.front();
            travelling.pop_front();
            ht::note("response to flop %d after seeing flop %d, down %d", r.flop, seenFlop, int(seenDown));
            if (!paddockflop::standIsStale(seenCount, r.count))
                body = r.flop;
            CHECK(!seenDown || body >= seenFlop);
            CHECK(r.flop < seenFlop || body == r.flop);
        }
    }
}

HORSETEST_MAIN()
