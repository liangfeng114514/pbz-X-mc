#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace stage::view {
// Control-plane metadata only, not pixels, matrices, or a synchronization primitive.
// The caller must obtain a complete immutable packet and an actual shared-fence reading.
constexpr uint32_t magic = 0x3143534d; // MSC1
constexpr uint16_t version = 1;
constexpr size_t wireSize = 56;
using Wire = std::array<uint8_t, wireSize>;
enum class Kind : uint16_t { request = 1, rendered = 2 };
struct Id {
    uint64_t session{}, view{}, surface{};
    uint32_t width{}, height{};
    constexpr bool operator==(const Id&) const = default;
};
struct Packet {
    Kind kind{};
    Id id{};
    uint64_t frame{}, ready{};
};
constexpr bool positive(uint64_t n) { return n && n <= 0x7fff'ffff'ffff'ffffULL; }
constexpr bool valid(Id id) {
    return positive(id.session) && positive(id.view) && positive(id.surface) &&
           id.width && id.width <= 16384 && id.height && id.height <= 16384;
}
constexpr bool valid(Packet p) {
    return valid(p.id) && ((p.kind == Kind::request && !p.frame && !p.ready) ||
                          (p.kind == Kind::rendered && positive(p.frame) && positive(p.ready)));
}
constexpr void put(Wire& b, size_t at, size_t n, uint64_t v) {
    for (size_t i = 0; i < n; ++i) { b[at+i] = static_cast<uint8_t>(v); v >>= 8; }
}
constexpr uint64_t get(const Wire& b, size_t at, size_t n) {
    uint64_t v = 0;
    for (size_t i = 0; i < n; ++i) v |= uint64_t(b[at+i]) << (8*i);
    return v;
}
constexpr std::optional<Wire> encode(Packet p) {
    if (!valid(p)) return {};
    Wire b{};
    put(b, 0, 4, magic); put(b, 4, 2, version); put(b, 6, 2, static_cast<uint16_t>(p.kind));
    put(b, 8, 8, p.id.session); put(b, 16, 8, p.id.view); put(b, 24, 8, p.id.surface);
    put(b, 32, 4, p.id.width); put(b, 36, 4, p.id.height);
    put(b, 40, 8, p.frame); put(b, 48, 8, p.ready);
    return b;
}
constexpr std::optional<Packet> decode(const Wire& b) {
    if (get(b, 0, 4) != magic || get(b, 4, 2) != version) return {};
    Packet p{static_cast<Kind>(get(b, 6, 2)),
             {get(b, 8, 8), get(b, 16, 8), get(b, 24, 8),
              static_cast<uint32_t>(get(b, 32, 4)), static_cast<uint32_t>(get(b, 36, 4))},
             get(b, 40, 8), get(b, 48, 8)};
    if (!valid(p)) return {};
    return p;
}

// One render-thread ledger per explicit connection session. Keeping the session through
// invalidation avoids accepting an old reply after suspension. New peer = new session.
class MatchGate {
public:
    constexpr MatchGate(uint64_t session, uint64_t maxAgeNs) : session_(session), budget_(maxAgeNs) {}
    constexpr bool latch(Packet p, uint64_t nowNs) {
        if (!budget_ || !valid(p) || p.kind != Kind::request || p.id.session != session_ ||
            p.id.view <= last_.view || p.id.surface < last_.surface) return false;
        if (p.id.surface == last_.surface && (p.id.width != last_.width || p.id.height != last_.height))
            return false;
        last_ = p.id;
        requestedNs_ = nowNs;
        pending_ = true;
        return true;
    }
    constexpr void invalidate() { pending_ = false; }
    // surfaceRetained is a consumer-owned lease on this specific slot and generation.
    // Fence completion alone does not prove the producer hasn't reused the slot.
    constexpr bool accept(Packet p, uint64_t nowNs, uint64_t completedFence, bool surfaceRetained) {
        if (!pending_) return false;
        if (nowNs < requestedNs_ || nowNs - requestedNs_ > budget_) { invalidate(); return false; }
        // D3D12 returns UINT64_MAX if the device was removed. Do not accept that as ready.
        if (!surfaceRetained || !valid(p) || p.kind != Kind::rendered || p.id != last_ ||
            !positive(completedFence) || completedFence < p.ready || p.frame <= lastFrame_ ||
            (p.id.surface == lastFenceSurface_ && p.ready <= lastFence_)) return false;
        lastFrame_ = p.frame;
        lastFence_ = p.ready;
        lastFenceSurface_ = p.id.surface;
        invalidate();
        return true;
    }
private:
    uint64_t session_, budget_;
    Id last_{};
    uint64_t requestedNs_{}, lastFrame_{}, lastFence_{}, lastFenceSurface_{};
    bool pending_{};
};
} // namespace stage::view
