#include "engine/ecs/World.h"

namespace tungsten {

Entity World::CreateEntity(std::string_view name) {
    const Entity e = m_registry.create();
    m_registry.emplace<TagComponent>(e, std::string(name));
    m_registry.emplace<TransformComponent>(e);
    m_registry.emplace<HierarchyComponent>(e);
    return e;
}

bool World::IsValid(Entity entity) const {
    return entity != NullEntity && m_registry.valid(entity);
}

void World::DestroyEntity(Entity entity) {
    if (!IsValid(entity)) {
        return;
    }
    DetachFromParent(entity);
    DestroyEntityRecursive(entity);
}

void World::DestroyEntityRecursive(Entity entity) {
    if (!IsValid(entity)) {
        return;
    }
    // Collect children before destroying since destroying mutates hierarchy links.
    std::vector<Entity> children;
    if (const auto* hier = m_registry.try_get<HierarchyComponent>(entity)) {
        Entity cur = hier->firstChild;
        while (cur != NullEntity && m_registry.valid(cur)) {
            children.push_back(cur);
            const auto* childHier = m_registry.try_get<HierarchyComponent>(cur);
            cur = childHier ? childHier->nextSibling : NullEntity;
        }
    }
    for (Entity child : children) {
        DestroyEntityRecursive(child);
    }
    m_registry.destroy(entity);
}

bool World::IsDescendantOf(Entity candidate, Entity ancestor) const {
    if (!IsValid(candidate) || !IsValid(ancestor)) {
        return false;
    }
    Entity cur = candidate;
    while (cur != NullEntity && m_registry.valid(cur)) {
        if (cur == ancestor) {
            return true;
        }
        const auto* hier = m_registry.try_get<HierarchyComponent>(cur);
        cur = hier ? hier->parent : NullEntity;
    }
    return false;
}

void World::DetachFromParent(Entity child) {
    if (!IsValid(child)) {
        return;
    }
    auto* childHier = m_registry.try_get<HierarchyComponent>(child);
    if (!childHier || childHier->parent == NullEntity) {
        return;
    }

    const Entity oldParent = childHier->parent;
    auto* parentHier = m_registry.try_get<HierarchyComponent>(oldParent);
    if (parentHier && parentHier->firstChild == child) {
        parentHier->firstChild = childHier->nextSibling;
    }

    if (childHier->prevSibling != NullEntity && m_registry.valid(childHier->prevSibling)) {
        if (auto* prevHier = m_registry.try_get<HierarchyComponent>(childHier->prevSibling)) {
            prevHier->nextSibling = childHier->nextSibling;
        }
    }
    if (childHier->nextSibling != NullEntity && m_registry.valid(childHier->nextSibling)) {
        if (auto* nextHier = m_registry.try_get<HierarchyComponent>(childHier->nextSibling)) {
            nextHier->prevSibling = childHier->prevSibling;
        }
    }

    childHier->parent = NullEntity;
    childHier->prevSibling = NullEntity;
    childHier->nextSibling = NullEntity;

    if (auto* xf = m_registry.try_get<TransformComponent>(child)) {
        xf->dirty = true;
    }
}

bool World::SetParent(Entity child, Entity parent) {
    if (!IsValid(child)) {
        return false;
    }
    if (parent == NullEntity) {
        DetachFromParent(child);
        return true;
    }
    if (!IsValid(parent) || child == parent || IsDescendantOf(parent, child)) {
        return false;
    }

    DetachFromParent(child);

    auto& childHier = m_registry.get_or_emplace<HierarchyComponent>(child);
    auto& parentHier = m_registry.get_or_emplace<HierarchyComponent>(parent);

    childHier.parent = parent;
    childHier.prevSibling = NullEntity;
    childHier.nextSibling = parentHier.firstChild;

    if (parentHier.firstChild != NullEntity && m_registry.valid(parentHier.firstChild)) {
        if (auto* oldFirstHier = m_registry.try_get<HierarchyComponent>(parentHier.firstChild)) {
            oldFirstHier->prevSibling = child;
        }
    }
    parentHier.firstChild = child;

    if (auto* xf = m_registry.try_get<TransformComponent>(child)) {
        xf->dirty = true;
    }
    return true;
}

Entity World::GetParent(Entity entity) const {
    if (!IsValid(entity)) {
        return NullEntity;
    }
    const auto* hier = m_registry.try_get<HierarchyComponent>(entity);
    return hier ? hier->parent : NullEntity;
}

std::vector<Entity> World::GetChildren(Entity parent) const {
    std::vector<Entity> children;
    if (!IsValid(parent)) {
        return children;
    }
    const auto* hier = m_registry.try_get<HierarchyComponent>(parent);
    Entity cur = hier ? hier->firstChild : NullEntity;
    while (cur != NullEntity && m_registry.valid(cur)) {
        children.push_back(cur);
        const auto* childHier = m_registry.try_get<HierarchyComponent>(cur);
        cur = childHier ? childHier->nextSibling : NullEntity;
    }
    return children;
}

Entity World::FindByName(std::string_view name) const {
    auto view = m_registry.view<const TagComponent>();
    for (Entity e : view) {
        if (view.get<const TagComponent>(e).name == name) {
            return e;
        }
    }
    return NullEntity;
}

size_t World::EntityCount() const {
    const auto* storage = m_registry.storage<Entity>();
    return storage ? storage->free_list() : 0u;
}

void World::Clear() {
    m_registry.clear();
}

} // namespace tungsten
