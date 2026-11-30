#pragma once

#include "engine/audio/AudioTypes.h"
#include "engine/core/AssetHandle.h"
#include "engine/core/AssetRegistry.h"
#include "engine/core/Math.h"
#include "engine/core/Types.h"

#include <cstdint>
#include <memory>
#include <string>

namespace tungsten {

class World;

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool Initialize(const AudioConfig& config = {});
    void Shutdown();

    bool IsInitialized() const;
    bool IsNoDevice() const;

    AssetHandle<AudioClip> LoadClip(const std::string& path);
    bool ReloadClip(const AssetHandle<AudioClip>& handle, std::string* outError = nullptr);
    bool ReloadByPath(const std::string& path, std::string* outError = nullptr);

    void Update(World& world);
    void StopAll();
    void SetPaused(bool paused);
    bool IsPaused() const;

    bool PlayOneShot2D(
        const AssetHandle<AudioClip>& clip,
        float volume = 1.0f,
        float pitch = 1.0f);

    bool PlayOneShot3D(
        const AssetHandle<AudioClip>& clip,
        const Vec3& position,
        float volume = 1.0f,
        float pitch = 1.0f,
        float minDistance = 1.5f,
        float maxDistance = 40.0f,
        float rolloff = 1.0f);

    void SetMasterVolume(float volume);
    float GetMasterVolume() const;
    void SetMuted(bool muted);
    bool IsMuted() const;

    bool ReadMixedFrames(float* outInterleaved, uint64_t frameCount);

    size_t GetActiveSourceCount() const;
    size_t GetActiveOneShotCount() const;

    AssetRegistry<AudioClip>& Registry() { return m_registry; }
    const AssetRegistry<AudioClip>& Registry() const { return m_registry; }

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    AssetRegistry<AudioClip> m_registry;
};

} // namespace tungsten
