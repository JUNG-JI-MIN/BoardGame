#pragma once

#include <DirectXMath.h>
#include <array>
#include <cstdint>

namespace room_shadows {
inline constexpr DirectX::XMFLOAT4 Lamp{0, 2.85f, 0.12f, 1};
inline constexpr DirectX::XMFLOAT4 Origin{-5.40f, -0.13f, -5.40f, 0};
inline constexpr DirectX::XMFLOAT4 Extent{10.80f, 3.83f, 10.80f, 0};
inline constexpr std::uint32_t Width = 160;
inline constexpr std::uint32_t Height = 56;
inline constexpr std::uint32_t Depth = 160;
inline constexpr unsigned MinSeats = 2;
inline constexpr unsigned MaxSeats = 6;
inline constexpr unsigned LayoutCount = MaxSeats - MinSeats + 1;
inline constexpr std::size_t VolumeBytes = Width * Height * Depth;
inline constexpr std::array Header{0x31534742u, Width, Height, Depth, MinSeats, MaxSeats};
}
