#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace tungsten {

class AudioEngine;
class GltfLoader;
class MaterialManager;

enum class HotReloadAssetType {
    Unknown = 0,
    Material,
    GltfModel,
    AudioClip
};

struct HotReloadEvent {
    std::string path;
    HotReloadAssetType type = HotReloadAssetType::Unknown;
    bool success = false;
    std::string message;
    double timestampSec = 0.0;
};

class AssetHotReloader {
public:
    using EventCallback = std::function<void(const HotReloadEvent&)>;

    AssetHotReloader() = default;

    void BindSubsystems(MaterialManager* materials, GltfLoader* gltf, AudioEngine* audio);

    void WatchDirectory(const std::string& directory, bool recursive = true);
    void WatchFile(const std::string& path, HotReloadAssetType type = HotReloadAssetType::Unknown);
    void ClearWatches();

    void SetEnabled(bool enabled) { m_enabled = enabled; }
    bool IsEnabled() const { return m_enabled; }

    void SetPollInterval(float seconds);
    float GetPollInterval() const { return m_pollIntervalSec; }

    // Polls watched directories and files. Returns the number of reload attempts triggered.
    size_t Poll(float deltaSeconds);

    bool ForceReloadFile(const std::string& path, std::string* outError = nullptr);
    size_t ForceReloadAll();

    void SetEventCallback(EventCallback cb) { m_callback = std::move(cb); }
    const std::vector<HotReloadEvent>& GetRecentEvents() const { return m_events; }
    void ClearEvents() { m_events.clear(); }

    size_t GetWatchedFileCount() const { return m_watchedFiles.size(); }

    static HotReloadAssetType InferAssetType(const std::string& path);

private:
    struct WatchedDirectory {
        std::string path;
        bool recursive = true;
    };

    struct WatchedFile {
        std::string path;
        HotReloadAssetType type = HotReloadAssetType::Unknown;
        std::filesystem::file_time_type lastWriteTime{};
        uintmax_t fileSize = 0;
        bool hasStat = false;
    };

    void ScanDirectory(const WatchedDirectory& dir);
    bool TryStatFile(const std::string& path, std::filesystem::file_time_type& outTime, uintmax_t& outSize) const;
    void RecordEvent(const std::string& path, HotReloadAssetType type, bool success, const std::string& message);

    MaterialManager* m_materials = nullptr;
    GltfLoader* m_gltf = nullptr;
    AudioEngine* m_audio = nullptr;

    std::vector<WatchedDirectory> m_watchedDirs;
    std::vector<WatchedFile> m_watchedFiles;
    std::vector<HotReloadEvent> m_events;
    EventCallback m_callback;

    bool m_enabled = true;
    float m_pollIntervalSec = 0.25f;
    float m_pollAccumSec = 0.0f;
    double m_elapsedSec = 0.0;
};

} // namespace tungsten
