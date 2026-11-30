#pragma once

#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace tungsten {

template <typename T>
class AssetRegistry;

namespace detail {

template <typename T>
struct AssetSlot {
    std::unique_ptr<T> asset;
    std::string key;
    uint32_t generation = 1;
    uint32_t refCount = 0;
    bool occupied = false;
};

template <typename T>
struct AssetRegistryState {
    using UnloadCallback = std::function<void(T&)>;

    std::vector<AssetSlot<T>> slots;
    std::vector<uint32_t> freeIndices;
    UnloadCallback onUnload;
    bool autoUnloadOnZeroRef = true;
    size_t liveCount = 0;

    bool IsSlotValid(uint32_t index, uint32_t generation) const {
        if (index >= slots.size()) {
            return false;
        }
        const auto& slot = slots[index];
        return slot.occupied && slot.generation == generation && slot.asset != nullptr;
    }

    void ReleaseSlotAsset(AssetSlot<T>& slot) {
        if (slot.asset) {
            if (onUnload) {
                onUnload(*slot.asset);
            }
            slot.asset.reset();
        }
    }

    void UnloadSlot(uint32_t index) {
        if (index >= slots.size()) {
            return;
        }
        auto& slot = slots[index];
        if (!slot.occupied) {
            return;
        }
        ReleaseSlotAsset(slot);
        slot.occupied = false;
        slot.key.clear();
        slot.refCount = 0;
        ++slot.generation;
        if (slot.generation == 0) {
            slot.generation = 1;
        }
        freeIndices.push_back(index);
        if (liveCount > 0) {
            --liveCount;
        }
    }

    void IncrementRef(uint32_t index, uint32_t generation) {
        if (IsSlotValid(index, generation)) {
            ++slots[index].refCount;
        }
    }

    void DecrementRef(uint32_t index, uint32_t generation) {
        if (index >= slots.size()) {
            return;
        }
        auto& slot = slots[index];
        if (!slot.occupied || slot.generation != generation) {
            return;
        }
        if (slot.refCount > 0) {
            --slot.refCount;
        }
        if (slot.refCount == 0 && autoUnloadOnZeroRef) {
            UnloadSlot(index);
        }
    }
};

} // namespace detail

template <typename T>
class AssetHandle {
public:
    static constexpr uint32_t InvalidSlot = std::numeric_limits<uint32_t>::max();

    AssetHandle() = default;

    AssetHandle(const AssetHandle& other)
        : m_state(other.m_state)
        , m_slotIndex(other.m_slotIndex)
        , m_generation(other.m_generation) {
        if (auto state = m_state.lock()) {
            state->IncrementRef(m_slotIndex, m_generation);
        }
    }

    AssetHandle(AssetHandle&& other) noexcept
        : m_state(std::move(other.m_state))
        , m_slotIndex(other.m_slotIndex)
        , m_generation(other.m_generation) {
        other.m_slotIndex = InvalidSlot;
        other.m_generation = 0;
    }

    ~AssetHandle() {
        Reset();
    }

    AssetHandle& operator=(const AssetHandle& other) {
        if (this == &other) {
            return *this;
        }
        Reset();
        m_state = other.m_state;
        m_slotIndex = other.m_slotIndex;
        m_generation = other.m_generation;
        if (auto state = m_state.lock()) {
            state->IncrementRef(m_slotIndex, m_generation);
        }
        return *this;
    }

    AssetHandle& operator=(AssetHandle&& other) noexcept {
        if (this == &other) {
            return *this;
        }
        Reset();
        m_state = std::move(other.m_state);
        m_slotIndex = other.m_slotIndex;
        m_generation = other.m_generation;
        other.m_slotIndex = InvalidSlot;
        other.m_generation = 0;
        return *this;
    }

    void Reset() {
        if (m_slotIndex != InvalidSlot) {
            if (auto state = m_state.lock()) {
                state->DecrementRef(m_slotIndex, m_generation);
            }
        }
        m_state.reset();
        m_slotIndex = InvalidSlot;
        m_generation = 0;
    }

    bool IsValid() const {
        if (m_slotIndex == InvalidSlot) {
            return false;
        }
        auto state = m_state.lock();
        return state && state->IsSlotValid(m_slotIndex, m_generation);
    }

    explicit operator bool() const { return IsValid(); }

    T* Get() const {
        if (m_slotIndex == InvalidSlot) {
            return nullptr;
        }
        auto state = m_state.lock();
        if (!state || !state->IsSlotValid(m_slotIndex, m_generation)) {
            return nullptr;
        }
        return state->slots[m_slotIndex].asset.get();
    }

    T* operator->() const { return Get(); }
    T& operator*() const { return *Get(); }

    uint32_t SlotIndex() const { return m_slotIndex; }
    uint32_t Generation() const { return m_generation; }

    uint32_t RefCount() const {
        if (m_slotIndex == InvalidSlot) {
            return 0;
        }
        auto state = m_state.lock();
        if (!state || !state->IsSlotValid(m_slotIndex, m_generation)) {
            return 0;
        }
        return state->slots[m_slotIndex].refCount;
    }

    bool operator==(const AssetHandle& other) const {
        return m_slotIndex == other.m_slotIndex && m_generation == other.m_generation &&
               !m_state.owner_before(other.m_state) && !other.m_state.owner_before(m_state);
    }

    bool operator!=(const AssetHandle& other) const {
        return !(*this == other);
    }

private:
    friend class AssetRegistry<T>;

    AssetHandle(std::weak_ptr<detail::AssetRegistryState<T>> state,
                uint32_t slotIndex, uint32_t generation)
        : m_state(std::move(state))
        , m_slotIndex(slotIndex)
        , m_generation(generation) {}

    std::weak_ptr<detail::AssetRegistryState<T>> m_state;
    uint32_t m_slotIndex = InvalidSlot;
    uint32_t m_generation = 0;
};

} // namespace tungsten
