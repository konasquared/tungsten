#pragma once

#include "engine/core/Types.h"
#include "engine/ecs/Components.h"

#include <entt/entt.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace tungsten {

class World {
public:
    World() = default;
    ~World() = default;

    World(const World&) = delete;
    World& operator=(const World&) = delete;
    World(World&&) noexcept = default;
    World& operator=(World&&) noexcept = default;

    Entity CreateEntity(std::string_view name = "Entity");
    void DestroyEntity(Entity entity);
    bool IsValid(Entity entity) const;

    bool SetParent(Entity child, Entity parent);
    void DetachFromParent(Entity child);
    Entity GetParent(Entity entity) const;
    std::vector<Entity> GetChildren(Entity parent) const;
    bool IsDescendantOf(Entity candidate, Entity ancestor) const;

    Entity FindByName(std::string_view name) const;
    size_t EntityCount() const;
    void Clear();

    template <typename T, typename... Args>
    T& AddComponent(Entity entity, Args&&... args) {
        return m_registry.emplace_or_replace<T>(entity, std::forward<Args>(args)...);
    }

    template <typename T>
    bool HasComponent(Entity entity) const {
        return IsValid(entity) && m_registry.all_of<T>(entity);
    }

    template <typename T>
    T& GetComponent(Entity entity) {
        return m_registry.get<T>(entity);
    }

    template <typename T>
    const T& GetComponent(Entity entity) const {
        return m_registry.get<T>(entity);
    }

    template <typename T>
    T* TryGetComponent(Entity entity) {
        if (!IsValid(entity)) {
            return nullptr;
        }
        return m_registry.try_get<T>(entity);
    }

    template <typename T>
    const T* TryGetComponent(Entity entity) const {
        if (!IsValid(entity)) {
            return nullptr;
        }
        return m_registry.try_get<T>(entity);
    }

    template <typename T>
    void RemoveComponent(Entity entity) {
        if (IsValid(entity)) {
            m_registry.remove<T>(entity);
        }
    }

    entt::registry& Registry() { return m_registry; }
    const entt::registry& Registry() const { return m_registry; }

private:
    void DestroyEntityRecursive(Entity entity);

    entt::registry m_registry;
};

} // namespace tungsten
