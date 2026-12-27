#pragma once
#include <array>
#include <cstddef>
#include <optional>
#include <limits>

namespace stage::view {
// Row arrays x column-vector. Convert UE's storage convention at the caller.
// The input is an optical-space, unjittered PBZ projection, NOT world-to-clip.
using Matrix = std::array<std::array<double, 4>, 4>;
constexpr double absValue(double v) { return v < 0 ? -v : v; }
constexpr bool finiteValue(double v) {
    return v >= -std::numeric_limits<double>::max() && v <= std::numeric_limits<double>::max();
}
constexpr bool zero(double v) { return absValue(v) <= 1e-12; }

// +X right, +Y up in both camera spaces; PBZ +Z forward, GL -Z forward.
// Mirror only the camera-space forward AXIS, not the image or the rig's yaw.
// Keep focal lengths, skew and lens offsets. Device Z still comes from PBZWorldToClip,
// never from this GL raster projection. Log the supplied source clipping limits.
constexpr std::optional<Matrix> matchedGlLens(const Matrix& pbz, double nearBlocks, double farBlocks) {
    for (const auto& row : pbz)
        for (auto v : row) if (!finiteValue(v)) return {};
    if (!finiteValue(nearBlocks) || !finiteValue(farBlocks) || nearBlocks <= 0 || farBlocks <= nearBlocks ||
        !zero(pbz[0][3]) || !zero(pbz[1][3]) || !zero(pbz[2][0]) || !zero(pbz[2][1]) ||
        !zero(pbz[3][0]) || !zero(pbz[3][1]) || !zero(pbz[3][2] - 1) || !zero(pbz[3][3]) ||
        pbz[0][0] <= 0 || pbz[1][1] <= 0 || pbz[2][2] > 0 || pbz[2][3] <= 0) return {};
    // Reject singular image mapping and unsupported depth conventions; do not guess an ortho/oblique view.
    const auto determinant = pbz[0][0]*pbz[1][1] - pbz[0][1]*pbz[1][0];
    if (!finiteValue(determinant) || determinant <= 1e-12) return {};
    const auto ratio = nearBlocks/farBlocks;
    const auto a = -(1+ratio)/(1-ratio);
    const auto b = -(nearBlocks/(1-ratio))*2;
    if (!finiteValue(a) || !finiteValue(b) || b >= 0) return {};
    return Matrix{{
        {pbz[0][0],pbz[0][1],-pbz[0][2],0},
        {pbz[1][0],pbz[1][1],-pbz[1][2],0},
        {0,0,a,b},
        {0,0,-1,0}}};
}
} // namespace stage::view
