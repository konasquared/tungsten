#pragma once

#include <cstdint>
#include <entt/entt.hpp>

namespace tungsten {

using Entity = entt::entity;
inline constexpr Entity NullEntity = entt::null;

inline constexpr uint32_t InvalidBodyId = 0xFFFFFFFFu;

} // namespace tungsten
