#pragma once

#include "engine/core/AssetHandle.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace tungsten {

template <typename T>
class AssetRegistry {
public:
    using UnloadCallback = typename detail::AssetRegistryState<T>::UnloadCallback;

    AssetRegistry()
        : m_state(std::make_shared<detail::AssetRegistryState<T>>()) {}

    explicit AssetRegistry(UnloadCallback onUnload, bool autoUnloadOnZeroRef = true)
        : m_state(std::make_shared<detail::AssetRegistryState<T>>()) {
        m_state->onUnload = std::move(onUnload);
        m_state->autoUnloadOnZeroRef = autoUnloadOnZeroRef;
    }

    ~AssetRegistry() {
        Clear();
    }

    AssetRegistry(const AssetRegistry&) = delete;
    AssetRegistry& operator=(const AssetRegistry&) = delete;
    AssetRegistry(AssetRegistry&&) noexcept = default;
    AssetRegistry& operator=(AssetRegistry&&) noexcept = default;

    void SetUnloadCallback(UnloadCallback onUnload) {
        m_state->onUnload = std::move(onUnload);
    }

    void SetAutoUnloadOnZeroRef(bool enabled) {
        m_state->autoUnloadOnZeroRef = enabled;
    }

    template <typename... Args>
    AssetHandle<T> Emplace(std::string key, Args&&... args) {
        if (!key.empty()) {
            if (auto existing = FindByKey(key)) {
                return existing;
            }
        }
        return InsertSlot(std::move(key), std::make_unique<T>(std::forward<Args>(args)...));
    }

    template <typename LoaderFn>
    AssetHandle<T> Load(std::string_view key, LoaderFn&& loader) {
        if (!key.empty()) {
            if (auto existing = FindByKey(key)) {
                return existing;
            }
        }
        auto loaded = loader(key);
        if (!loaded) {
            return {};
        }
        return InsertSlot(std::string(key), std::move(loaded));
    }

    AssetHandle<T> FindByKey(std::string_view key) const {
        if (key.empty()) {
            return {};
        }
        for (uint32_t i = 0; i < static_cast<uint32_t>(m_state->slots.size()); ++i) {
            const auto& slot = m_state->slots[i];
            if (slot.occupied && slot.key == key && slot.asset != nullptr) {
                ++const_cast<detail::AssetSlot<T>&>(slot).refCount;
                return AssetHandle<T>(m_state, i, slot.generation);
            }
        }
        return {};
    }

    T* Get(const AssetHandle<T>& handle) const {
        if (!IsValid(handle)) {
            return nullptr;
        }
        return m_state->slots[handle.SlotIndex()].asset.get();
    }

    bool IsValid(const AssetHandle<T>& handle) const {
        auto state = handle.m_state.lock();
        return state && state.get() == m_state.get() &&
               m_state->IsSlotValid(handle.SlotIndex(), handle.Generation());
    }

    // Replaces the asset in-place while keeping all existing AssetHandles valid.
    bool Reload(const AssetHandle<T>& handle, std::unique_ptr<T> replacement) {
        if (!replacement || !IsValid(handle)) {
            return false;
        }
        auto& slot = m_state->slots[handle.SlotIndex()];
        m_state->ReleaseSlotAsset(slot);
        slot.asset = std::move(replacement);
        return true;
    }

    template <typename... Args>
    bool ReloadEmplace(const AssetHandle<T>& handle, Args&&... args) {
        return Reload(handle, std::make_unique<T>(std::forward<Args>(args)...));
    }

    bool ReloadByKey(std::string_view key, std::unique_ptr<T> replacement) {
        if (!replacement || key.empty()) {
            return false;
        }
        for (auto& slot : m_state->slots) {
            if (slot.occupied && slot.key == key) {
                m_state->ReleaseSlotAsset(slot);
                slot.asset = std::move(replacement);
                return true;
            }
        }
        return false;
    }

    void Unload(const AssetHandle<T>& handle) {
        if (!IsValid(handle)) {
            return;
        }
        m_state->UnloadSlot(handle.SlotIndex());
    }

    void Clear() {
        if (!m_state) {
            return;
        }
        for (uint32_t i = 0; i < static_cast<uint32_t>(m_state->slots.size()); ++i) {
            if (m_state->slots[i].occupied) {
                m_state->UnloadSlot(i);
            }
        }
    }

    size_t Count() const {
        return m_state->liveCount;
    }

    template <typename Fn>
    void ForEach(Fn&& fn) {
        for (uint32_t i = 0; i < static_cast<uint32_t>(m_state->slots.size()); ++i) {
            auto& slot = m_state->slots[i];
            if (slot.occupied && slot.asset) {
                fn(*slot.asset);
            }
        }
    }

    template <typename Fn>
    void ForEachHandle(Fn&& fn) const {
        for (uint32_t i = 0; i < static_cast<uint32_t>(m_state->slots.size()); ++i) {
            const auto& slot = m_state->slots[i];
            if (slot.occupied && slot.asset) {
                ++const_cast<detail::AssetSlot<T>&>(slot).refCount;
                AssetHandle<T> handle(m_state, i, slot.generation);
                fn(handle);
            }
        }
    }

private:
    AssetHandle<T> InsertSlot(std::string key, std::unique_ptr<T> asset) {
        uint32_t index = 0;
        if (!m_state->freeIndices.empty()) {
            index = m_state->freeIndices.back();
            m_state->freeIndices.pop_back();
        } else {
            index = static_cast<uint32_t>(m_state->slots.size());
            m_state->slots.emplace_back();
        }

        auto& slot = m_state->slots[index];
        slot.asset = std::move(asset);
        slot.key = std::move(key);
        slot.occupied = true;
        slot.refCount = 1;
        if (slot.generation == 0) {
            slot.generation = 1;
        }
        ++m_state->liveCount;

        return AssetHandle<T>(m_state, index, slot.generation);
    }

    std::shared_ptr<detail::AssetRegistryState<T>> m_state;
};

} // namespace tungsten
