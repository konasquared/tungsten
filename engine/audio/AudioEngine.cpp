#include "engine/audio/AudioEngine.h"

#include "engine/core/Log.h"
#include "engine/core/Vfs.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/World.h"

#include <miniaudio.h>

#include <algorithm>
#include <limits>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace tungsten {

namespace {

Vec3 SafeDir(const Mat4& m, const Vec3& localAxis, const Vec3& fallback) {
    const Vec3 v = m.upperLeft() * localAxis;
    const float len = Length(v);
    return (len > 1e-6f) ? (v / len) : fallback;
}

struct MiniaudioVfs {
    // miniaudio interprets the first member of ma_vfs as its callback table.
    ma_vfs_callbacks callbacks{};
    VirtualFileSystem* vfs = nullptr;

    MiniaudioVfs() {
        callbacks.onOpen = [](ma_vfs* self, const char* path, ma_uint32 mode, ma_vfs_file* file) {
            if (mode != MA_OPEN_MODE_READ) return MA_ACCESS_DENIED;
            const auto* adapter = static_cast<MiniaudioVfs*>(self);
            if (!adapter->vfs) return MA_DOES_NOT_EXIST;
            try {
                auto stream = adapter->vfs->OpenRead(path);
                if (!stream) return MA_DOES_NOT_EXIST;
                *file = stream.release();
                return MA_SUCCESS;
            } catch (...) {
                return MA_IO_ERROR;
            }
        };
        callbacks.onClose = [](ma_vfs*, ma_vfs_file file) {
            delete static_cast<IVfsReadStream*>(file);
            return MA_SUCCESS;
        };
        callbacks.onRead = [](ma_vfs*, ma_vfs_file file, void* dst, size_t bytes, size_t* read) {
            try {
                auto& stream = *static_cast<IVfsReadStream*>(file);
                const size_t count = stream.Read(dst, bytes);
                if (read) *read = count;
                if (count == 0 && bytes != 0) return stream.Eof() ? MA_AT_END : MA_IO_ERROR;
                return MA_SUCCESS;
            } catch (...) {
                if (read) *read = 0;
                return MA_IO_ERROR;
            }
        };
        callbacks.onSeek = [](ma_vfs*, ma_vfs_file file, ma_int64 offset, ma_seek_origin origin) {
            SeekOrigin seekOrigin;
            switch (origin) {
            case ma_seek_origin_start: seekOrigin = SeekOrigin::Begin; break;
            case ma_seek_origin_current: seekOrigin = SeekOrigin::Current; break;
            case ma_seek_origin_end: seekOrigin = SeekOrigin::End; break;
            default: return MA_INVALID_ARGS;
            }
            try {
                return static_cast<IVfsReadStream*>(file)->Seek(offset, seekOrigin) ? MA_SUCCESS : MA_BAD_SEEK;
            } catch (...) {
                return MA_IO_ERROR;
            }
        };
        callbacks.onTell = [](ma_vfs*, ma_vfs_file file, ma_int64* cursor) {
            try {
                const uint64_t position = static_cast<IVfsReadStream*>(file)->Tell();
                if (position > std::numeric_limits<ma_int64>::max()) return MA_OUT_OF_RANGE;
                *cursor = static_cast<ma_int64>(position);
                return MA_SUCCESS;
            } catch (...) {
                return MA_IO_ERROR;
            }
        };
        callbacks.onInfo = [](ma_vfs*, ma_vfs_file file, ma_file_info* info) {
            try {
                info->sizeInBytes = static_cast<IVfsReadStream*>(file)->Size();
                return MA_SUCCESS;
            } catch (...) {
                return MA_IO_ERROR;
            }
        };
    }
};

static_assert(std::is_standard_layout_v<MiniaudioVfs>);

void ApplySoundSpatialSettings(
    ma_sound* sound,
    bool spatial,
    const Vec3& pos,
    float minDistance,
    float maxDistance,
    float rolloff) {
    if (!sound) {
        return;
    }
    if (spatial) {
        ma_sound_set_spatialization_enabled(sound, MA_TRUE);
        ma_sound_set_positioning(sound, ma_positioning_absolute);
        ma_sound_set_attenuation_model(sound, ma_attenuation_model_inverse);
        ma_sound_set_min_distance(sound, std::max(0.05f, minDistance));
        ma_sound_set_max_distance(sound, std::max(minDistance + 0.1f, maxDistance));
        ma_sound_set_rolloff(sound, std::max(0.0f, rolloff));
        ma_sound_set_position(sound, pos.x, pos.y, pos.z);
    } else {
        ma_sound_set_spatialization_enabled(sound, MA_FALSE);
    }
}

} // namespace

struct AudioEngine::Impl {
    AudioConfig config;
    MiniaudioVfs fileSystem;
    ma_engine engine{};
    bool initialized = false;
    bool noDevice = false;
    bool muted = false;
    bool paused = false;
    float masterVolume = 1.0f;

    struct SourceInstance {
        ma_sound sound{};
        bool soundInit = false;
        uint32_t clipSlot = 0;
        uint32_t clipGen = 0;
        uint64_t clipVersion = 0;
        bool awakeHandled = false;
        bool pausedByEngine = false;
    };

    struct OneShotSlot {
        ma_sound sound{};
        bool active = false;
        uint64_t age = 0;
    };

    std::unordered_map<Entity, std::unique_ptr<SourceInstance>> entitySources;
    std::vector<std::unique_ptr<OneShotSlot>> oneShotPool;
    uint64_t nextAge = 1;

    void CleanupOneShotSlot(OneShotSlot& slot) {
        if (slot.active) {
            ma_sound_stop(&slot.sound);
            ma_sound_uninit(&slot.sound);
            slot.active = false;
        }
    }

    OneShotSlot* AcquireOneShotSlot() {
        for (auto& slot : oneShotPool) {
            if (!slot->active) {
                return slot.get();
            }
            if (!ma_sound_is_playing(&slot->sound) || ma_sound_at_end(&slot->sound)) {
                CleanupOneShotSlot(*slot);
                return slot.get();
            }
        }
        // Pool full: steal oldest voice
        OneShotSlot* oldest = nullptr;
        for (auto& slot : oneShotPool) {
            if (!oldest || slot->age < oldest->age) {
                oldest = slot.get();
            }
        }
        if (oldest) {
            CleanupOneShotSlot(*oldest);
        }
        return oldest;
    }

    bool InitOneShot(
        const AudioClip& clip,
        bool spatial,
        const Vec3& pos,
        float volume,
        float pitch,
        float minDistance,
        float maxDistance,
        float rolloff) {
        if (!initialized || clip.path.empty()) {
            return false;
        }
        OneShotSlot* slot = AcquireOneShotSlot();
        if (!slot) {
            return false;
        }

        ma_uint32 flags = MA_SOUND_FLAG_DECODE;
        if (!spatial) {
            flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;
        }

        const ma_result res = ma_sound_init_from_file(
            &engine,
            clip.path.c_str(),
            flags,
            nullptr,
            nullptr,
            &slot->sound);
        if (res != MA_SUCCESS) {
            TUNGSTEN_LOG_WARN("Audio", "Failed to start one-shot '{}': ma_result={}", clip.path, static_cast<int>(res));
            return false;
        }

        slot->active = true;
        slot->age = nextAge++;

        ma_sound_set_looping(&slot->sound, MA_FALSE);
        ma_sound_set_volume(&slot->sound, std::max(0.0f, volume));
        ma_sound_set_pitch(&slot->sound, std::clamp(pitch, 0.25f, 4.0f));
        ApplySoundSpatialSettings(&slot->sound, spatial, pos, minDistance, maxDistance, rolloff);
        ma_sound_start(&slot->sound);
        return true;
    }
};

AudioEngine::AudioEngine()
    : m_impl(std::make_unique<Impl>()) {}

AudioEngine::~AudioEngine() {
    Shutdown();
}

bool AudioEngine::Initialize(const AudioConfig& config) {
    if (m_impl->initialized) {
        return true;
    }

    m_impl->config = config;
    m_impl->fileSystem.vfs = config.vfs;
    m_impl->masterVolume = std::max(0.0f, config.masterVolume);

    ma_result res = MA_ERROR;
    bool usingNoDevice = config.preferNoDevice;

    if (!config.preferNoDevice) {
        ma_engine_config engCfg = ma_engine_config_init();
        engCfg.pResourceManagerVFS = &m_impl->fileSystem;
        engCfg.channels = config.channels;
        engCfg.sampleRate = config.sampleRate;
        res = ma_engine_init(&engCfg, &m_impl->engine);
        if (res != MA_SUCCESS) {
            TUNGSTEN_LOG_WARN(
                "Audio",
                "Audio device unavailable (ma_result={}); falling back to noDevice software mixer",
                static_cast<int>(res));
            usingNoDevice = true;
        }
    }

    if (usingNoDevice) {
        ma_engine_config engCfg = ma_engine_config_init();
        engCfg.pResourceManagerVFS = &m_impl->fileSystem;
        engCfg.noDevice = MA_TRUE;
        engCfg.channels = std::max(1u, config.channels);
        engCfg.sampleRate = std::max(8000u, config.sampleRate);
        res = ma_engine_init(&engCfg, &m_impl->engine);
        if (res != MA_SUCCESS) {
            TUNGSTEN_LOG_ERROR("Audio", "Failed to initialize miniaudio noDevice engine: {}", static_cast<int>(res));
            return false;
        }
    }

    m_impl->noDevice = usingNoDevice;
    m_impl->initialized = true;
    ma_engine_set_volume(&m_impl->engine, m_impl->muted ? 0.0f : m_impl->masterVolume);

    const uint32_t poolCount = std::max(4u, config.oneShotPoolSize);
    m_impl->oneShotPool.clear();
    m_impl->oneShotPool.reserve(poolCount);
    for (uint32_t i = 0; i < poolCount; ++i) {
        m_impl->oneShotPool.push_back(std::make_unique<Impl::OneShotSlot>());
    }

    TUNGSTEN_LOG_INFO(
        "Audio",
        "Initialized miniaudio engine (mode={}, sampleRate={}, channels={}, pool={})",
        m_impl->noDevice ? "noDevice" : "hardware",
        ma_engine_get_sample_rate(&m_impl->engine),
        ma_engine_get_channels(&m_impl->engine),
        poolCount);
    return true;
}

void AudioEngine::Shutdown() {
    if (!m_impl || !m_impl->initialized) {
        return;
    }

    for (auto& [entity, src] : m_impl->entitySources) {
        (void)entity;
        if (src && src->soundInit) {
            ma_sound_stop(&src->sound);
            ma_sound_uninit(&src->sound);
            src->soundInit = false;
        }
    }
    m_impl->entitySources.clear();

    for (auto& slot : m_impl->oneShotPool) {
        if (slot) {
            m_impl->CleanupOneShotSlot(*slot);
        }
    }
    m_impl->oneShotPool.clear();

    m_registry.Clear();

    ma_engine_uninit(&m_impl->engine);
    m_impl->fileSystem.vfs = nullptr;
    m_impl->initialized = false;
    m_impl->noDevice = false;
}

bool AudioEngine::IsInitialized() const {
    return m_impl && m_impl->initialized;
}

bool AudioEngine::IsNoDevice() const {
    return m_impl && m_impl->noDevice;
}

AssetHandle<AudioClip> AudioEngine::LoadClip(const std::string& path) {
    const auto normalized = NormalizeVirtualPath(path);
    if (!normalized || !m_impl->fileSystem.vfs) {
        return {};
    }
    return m_registry.Load(*normalized, [this](std::string_view key) -> std::unique_ptr<AudioClip> {
        const auto stat = m_impl->fileSystem.vfs->Stat(key);
        if (!stat.exists || stat.isDirectory) {
            TUNGSTEN_LOG_ERROR("Audio", "Audio clip '{}' does not exist", key);
            return nullptr;
        }
        auto clip = std::make_unique<AudioClip>();
        clip->name = VirtualPathFilename(key);
        clip->path = std::string(key);
        TUNGSTEN_LOG_INFO("Audio", "Registered audio clip '{}'", clip->name);
        return clip;
    });
}

bool AudioEngine::ReloadClip(const AssetHandle<AudioClip>& handle, std::string* outError) {
    if (!handle.IsValid()) {
        if (outError) {
            *outError = "Invalid AudioClip handle";
        }
        return false;
    }
    const AudioClip* current = handle.Get();
    if (!current || current->path.empty()) {
        if (outError) {
            *outError = "AudioClip has no source path";
        }
        return false;
    }
    const auto* vfs = m_impl->fileSystem.vfs;
    const auto stat = vfs ? vfs->Stat(current->path) : VfsStat{};
    if (!stat.exists || stat.isDirectory) {
        if (outError) {
            *outError = "Audio clip file does not exist: " + current->path;
        }
        return false;
    }

    auto replacement = std::make_unique<AudioClip>();
    replacement->name = current->name;
    replacement->path = current->path;
    replacement->version = current->version + 1;
    return m_registry.Reload(handle, std::move(replacement));
}

bool AudioEngine::ReloadByPath(const std::string& path, std::string* outError) {
    const auto normalized = NormalizeVirtualPath(path);
    std::vector<AssetHandle<AudioClip>> matching;
    m_registry.ForEachHandle([&](const AssetHandle<AudioClip>& handle) {
        const AudioClip* clip = handle.Get();
        if (clip && normalized && clip->path == *normalized) {
            matching.push_back(handle);
        }
    });
    if (matching.empty()) {
        if (outError) {
            *outError = "No loaded AudioClip matches " + path;
        }
        return false;
    }
    bool allOk = true;
    for (const auto& h : matching) {
        if (!ReloadClip(h, outError)) {
            allOk = false;
        }
    }
    return allOk;
}

void AudioEngine::StopAll() {
    if (!m_impl || !m_impl->initialized) {
        return;
    }
    for (auto& [entity, src] : m_impl->entitySources) {
        (void)entity;
        if (src && src->soundInit) {
            ma_sound_stop(&src->sound);
            ma_sound_uninit(&src->sound);
            src->soundInit = false;
        }
    }
    m_impl->entitySources.clear();

    for (auto& slot : m_impl->oneShotPool) {
        if (slot) {
            m_impl->CleanupOneShotSlot(*slot);
        }
    }
    m_impl->paused = false;
}

void AudioEngine::SetPaused(bool paused) {
    if (!m_impl || !m_impl->initialized || m_impl->paused == paused) {
        return;
    }
    m_impl->paused = paused;
    if (paused) {
        for (auto& [entity, src] : m_impl->entitySources) {
            (void)entity;
            if (src && src->soundInit && ma_sound_is_playing(&src->sound)) {
                ma_sound_stop(&src->sound);
                src->pausedByEngine = true;
            }
        }
        for (auto& slot : m_impl->oneShotPool) {
            if (slot && slot->active && ma_sound_is_playing(&slot->sound)) {
                ma_sound_stop(&slot->sound);
            }
        }
    } else {
        for (auto& [entity, src] : m_impl->entitySources) {
            (void)entity;
            if (src && src->soundInit && src->pausedByEngine) {
                ma_sound_start(&src->sound);
                src->pausedByEngine = false;
            }
        }
    }
}

bool AudioEngine::IsPaused() const {
    return m_impl && m_impl->paused;
}

void AudioEngine::Update(World& world) {
    if (!m_impl->initialized || m_impl->paused) {
        return;
    }

    // Reclaim finished one-shots
    for (auto& slot : m_impl->oneShotPool) {
        if (slot && slot->active &&
            (!ma_sound_is_playing(&slot->sound) || ma_sound_at_end(&slot->sound))) {
            m_impl->CleanupOneShotSlot(*slot);
        }
    }

    // 1. Sync AudioListener
    float listenerGain = 1.0f;
    auto listenerView = world.Registry().view<TransformComponent, AudioListenerComponent>();
    for (auto entity : listenerView) {
        const auto& lc = listenerView.get<AudioListenerComponent>(entity);
        if (!lc.active) {
            continue;
        }
        const auto& tc = listenerView.get<TransformComponent>(entity);
        const Vec3 pos = ExtractPosition(tc.interpolatedWorldMatrix);
        const Vec3 fwd = SafeDir(tc.interpolatedWorldMatrix, Vec3{0.0f, 0.0f, -1.0f}, Vec3{0.0f, 0.0f, -1.0f});
        const Vec3 up = SafeDir(tc.interpolatedWorldMatrix, Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f});

        ma_engine_listener_set_position(&m_impl->engine, 0, pos.x, pos.y, pos.z);
        ma_engine_listener_set_direction(&m_impl->engine, 0, fwd.x, fwd.y, fwd.z);
        ma_engine_listener_set_world_up(&m_impl->engine, 0, up.x, up.y, up.z);
        listenerGain = std::max(0.0f, lc.masterGain);
        break;
    }
    ma_engine_set_volume(&m_impl->engine, m_impl->muted ? 0.0f : (m_impl->masterVolume * listenerGain));

    // 2. Prune removed/changed AudioSources
    for (auto it = m_impl->entitySources.begin(); it != m_impl->entitySources.end();) {
        const Entity entity = it->first;
        const AudioSourceComponent* sc =
            world.IsValid(entity) ? world.TryGetComponent<AudioSourceComponent>(entity) : nullptr;
        const AudioClip* clipPtr = sc ? sc->clip.Get() : nullptr;
        const bool stale =
            !sc || !clipPtr ||
            it->second->clipSlot != sc->clip.SlotIndex() ||
            it->second->clipGen != sc->clip.Generation() ||
            it->second->clipVersion != clipPtr->version;
        if (stale) {
            if (it->second->soundInit) {
                ma_sound_stop(&it->second->sound);
                ma_sound_uninit(&it->second->sound);
                it->second->soundInit = false;
            }
            it = m_impl->entitySources.erase(it);
        } else {
            ++it;
        }
    }

    // 3. Create/update active AudioSources
    auto sourceView = world.Registry().view<TransformComponent, AudioSourceComponent>();
    for (auto entity : sourceView) {
        const auto& tc = sourceView.get<TransformComponent>(entity);
        auto& sc = sourceView.get<AudioSourceComponent>(entity);
        const AudioClip* clipPtr = sc.clip.Get();
        if (!clipPtr || clipPtr->path.empty()) {
            sc.isPlaying = false;
            continue;
        }

        auto existing = m_impl->entitySources.find(entity);
        Impl::SourceInstance* inst = nullptr;
        if (existing == m_impl->entitySources.end()) {
            auto created = std::make_unique<Impl::SourceInstance>();
            const ma_uint32 flags = MA_SOUND_FLAG_DECODE;
            const ma_result res = ma_sound_init_from_file(
                &m_impl->engine,
                clipPtr->path.c_str(),
                flags,
                nullptr,
                nullptr,
                &created->sound);
            if (res != MA_SUCCESS) {
                TUNGSTEN_LOG_WARN("Audio", "Failed to load AudioSource '{}': {}", clipPtr->path, static_cast<int>(res));
                sc.playRequested = false;
                sc.stopRequested = false;
                sc.pauseRequested = false;
                sc.isPlaying = false;
                continue;
            }
            created->soundInit = true;
            created->clipSlot = sc.clip.SlotIndex();
            created->clipGen = sc.clip.Generation();
            created->clipVersion = clipPtr->version;
            inst = created.get();
            m_impl->entitySources.emplace(entity, std::move(created));
        } else {
            inst = existing->second.get();
        }

        ma_sound_set_looping(&inst->sound, sc.loop ? MA_TRUE : MA_FALSE);
        ma_sound_set_volume(&inst->sound, std::max(0.0f, sc.volume));
        ma_sound_set_pitch(&inst->sound, std::clamp(sc.pitch, 0.25f, 4.0f));
        ApplySoundSpatialSettings(
            &inst->sound,
            sc.spatial,
            ExtractPosition(tc.interpolatedWorldMatrix),
            sc.minDistance,
            sc.maxDistance,
            sc.rolloff);

        if (sc.stopRequested) {
            ma_sound_stop(&inst->sound);
            ma_sound_seek_to_pcm_frame(&inst->sound, 0);
            sc.stopRequested = false;
        } else if (sc.pauseRequested) {
            ma_sound_stop(&inst->sound);
            sc.pauseRequested = false;
        }

        if ((!inst->awakeHandled && sc.playOnAwake) || sc.playRequested) {
            if (!ma_sound_is_playing(&inst->sound)) {
                if (ma_sound_at_end(&inst->sound)) {
                    ma_sound_seek_to_pcm_frame(&inst->sound, 0);
                }
                ma_sound_start(&inst->sound);
            }
            inst->awakeHandled = true;
            sc.playRequested = false;
        } else {
            inst->awakeHandled = true;
        }

        sc.isPlaying = (ma_sound_is_playing(&inst->sound) == MA_TRUE);
    }
}

bool AudioEngine::PlayOneShot2D(const AssetHandle<AudioClip>& clip, float volume, float pitch) {
    const AudioClip* ptr = clip.Get();
    if (!ptr) {
        return false;
    }
    return m_impl->InitOneShot(*ptr, false, Vec3{0.0f, 0.0f, 0.0f}, volume, pitch, 1.0f, 100.0f, 1.0f);
}

bool AudioEngine::PlayOneShot3D(
    const AssetHandle<AudioClip>& clip,
    const Vec3& position,
    float volume,
    float pitch,
    float minDistance,
    float maxDistance,
    float rolloff) {
    const AudioClip* ptr = clip.Get();
    if (!ptr) {
        return false;
    }
    return m_impl->InitOneShot(*ptr, true, position, volume, pitch, minDistance, maxDistance, rolloff);
}

void AudioEngine::SetMasterVolume(float volume) {
    m_impl->masterVolume = std::max(0.0f, volume);
    if (m_impl->initialized) {
        ma_engine_set_volume(&m_impl->engine, m_impl->muted ? 0.0f : m_impl->masterVolume);
    }
}

float AudioEngine::GetMasterVolume() const {
    return m_impl->masterVolume;
}

void AudioEngine::SetMuted(bool muted) {
    m_impl->muted = muted;
    if (m_impl->initialized) {
        ma_engine_set_volume(&m_impl->engine, m_impl->muted ? 0.0f : m_impl->masterVolume);
    }
}

bool AudioEngine::IsMuted() const {
    return m_impl->muted;
}

bool AudioEngine::ReadMixedFrames(float* outInterleaved, uint64_t frameCount) {
    if (!m_impl->initialized || !outInterleaved || frameCount == 0) {
        return false;
    }
    const ma_result res = ma_engine_read_pcm_frames(&m_impl->engine, outInterleaved, frameCount, nullptr);
    return res == MA_SUCCESS;
}

size_t AudioEngine::GetActiveSourceCount() const {
    return m_impl->entitySources.size();
}

size_t AudioEngine::GetActiveOneShotCount() const {
    size_t count = 0;
    for (const auto& slot : m_impl->oneShotPool) {
        if (slot && slot->active) {
            ++count;
        }
    }
    return count;
}

} // namespace tungsten
