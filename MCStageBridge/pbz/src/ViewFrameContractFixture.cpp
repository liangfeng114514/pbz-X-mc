#if defined(MCSTAGE_VIEW_CONTRACT_TEST)
#include "ViewFrameContract.hpp"

namespace {
using namespace stage::view;
constexpr Id canonical{0x0102030405060708ULL, 9, 3, 1024, 576};
constexpr Packet reply{Kind::rendered, canonical, 111, 0x1020304050607080ULL};
constexpr Wire golden{
    0x4d,0x53,0x43,0x31,1,0,2,0, 8,7,6,5,4,3,2,1,
    9,0,0,0,0,0,0,0, 3,0,0,0,0,0,0,0, 0,4,0,0,0x40,2,0,0,
    0x6f,0,0,0,0,0,0,0, 0x80,0x70,0x60,0x50,0x40,0x30,0x20,0x10};
static_assert(encode(reply).value() == golden);
static_assert(decode(golden).value().id == canonical);
static_assert(decode(golden).value().frame == reply.frame);
static_assert(decode(golden).value().ready == reply.ready);
constexpr Wire corrupt(size_t i, uint8_t v) { auto w = golden; w[i] = v; return w; }
static_assert(!decode(corrupt(0, 0)) && !decode(corrupt(4, 0)) && !decode(corrupt(6, 0)));
static_assert(!decode(corrupt(15, 0xff)) && !decode(corrupt(55, 0xff)) && !decode(corrupt(35, 1)));
static_assert(!encode({Kind::rendered, canonical, 111, 0}));
static_assert(!encode({Kind::request, canonical, 111, 0}));

constexpr bool gateCheck() {
    MatchGate gate{canonical.session, 50};
    Id next = canonical; ++next.view;
    if (!gate.latch({Kind::request, canonical}, 100)) return false;
    if (!gate.latch({Kind::request, next}, 110)) return false; // quick turn supersedes prior view
    if (gate.accept(reply, 111, reply.ready, true)) return false;
    const Packet changed{Kind::rendered, next, 112, 7};
    if (gate.accept(changed, 112, 7, false)) return false; // source no longer owns exact frame slot
    if (gate.accept(changed, 112, 6, true)) return false;  // GPU work still in flight
    if (gate.accept(changed, 112, UINT64_MAX, true)) return false; // D3D12 device lost
    if (!gate.accept(changed, 113, 7, true)) return false;
    if (gate.accept(changed, 114, 7, true)) return false;
    if (gate.latch({Kind::request, canonical}, 114)) return false;

    ++next.view; next.width = 1280; next.height = 720;
    if (gate.latch({Kind::request, next}, 115)) return false; // size changed without new surfaces
    ++next.surface;
    if (!gate.latch({Kind::request, next}, 116)) return false;
    auto mismatchedDimensions = next; --mismatchedDimensions.height;
    if (gate.accept({Kind::rendered, mismatchedDimensions, 113, 1}, 117, 1, true)) return false;
    if (gate.accept({Kind::rendered, next, 112, 1}, 117, 1, true)) return false;
    if (!gate.accept({Kind::rendered, next, 113, 1}, 118, 1, true)) return false; // new fence namespace
    ++next.view;
    if (!gate.latch({Kind::request, next}, 120)) return false;
    if (gate.accept({Kind::rendered, next, 114, 2}, 171, 2, true)) return false;
    if (gate.accept({Kind::rendered, next, 114, 2}, 121, 2, true)) return false; // expired stays invalid
    ++next.view;
    if (!gate.latch({Kind::request, next}, 175)) return false;
    gate.invalidate(); // world exit/pause/resize
    if (gate.accept({Kind::rendered, next, 114, 2}, 176, 2, true)) return false;
    if (gate.latch({Kind::request, next}, 177)) return false; // cannot resurrect last request
    ++next.view;
    if (!gate.latch({Kind::request, next}, 178)) return false;
    if (gate.accept({Kind::rendered, next, 114, 1}, 179, 2, true)) return false; // already consumed fence
    MatchGate rejoined{next.session+1, 50};
    if (rejoined.latch({Kind::request, next}, 180)) return false; // PID/sequence reuse on new session
    ++next.session; next.view = 1; next.surface = 1;
    return rejoined.latch({Kind::request, next}, 181) &&
           rejoined.accept({Kind::rendered, next, 1, 1}, 182, 1, true);
}
static_assert(gateCheck());
} // namespace
#endif
