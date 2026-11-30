#include "engine/core/HotReloader.h"

#include "engine/audio/AudioEngine.h"
#include "engine/core/Log.h"
#include "engine/render/GltfLoader.h"
#include "engine/render/MaterialManager.h"

#include <algorithm>
#include <cctype>

namespace tungsten {

namespace {

constexpr size_t kMaxHotReloadEvents = 256;

std::string ToLowerExt(const std::string& path) {
    std::string ext = std::filesystem::path(path).extension().string();
    for (char& ch : ext) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return ext;
}

std::string NormalizePath(const std::string& path) {
    std::error_code ec;
    const auto can = std::filesystem::weakly_canonical(path, ec);
    if (!ec) {
        return can.string();
    }
    return std::filesystem::path(path).lexically_normal().string();
}

} // namespace

HotReloadAssetType AssetHotReloader::InferAssetType(const std::string& path) {
    const std::string ext = ToLowerExt(path);
    if (ext == ".mat" || ext == ".filamat") {
        return HotReloadAssetType::Material;
    }
    if (ext == ".glb" || ext == ".gltf") {
        return HotReloadAssetType::GltfModel;
    }
    if (ext == ".wav" || ext == ".ogg" || ext == ".mp3" || ext == ".flac") {
        return HotReloadAssetType::AudioClip;
    }
    return HotReloadAssetType::Unknown;
}

void AssetHotReloader::BindSubsystems(MaterialManager* materials, GltfLoader* gltf, AudioEngine* audio) {
    m_materials = materials;
    m_gltf = gltf;
    m_audio = audio;
}

void AssetHotReloader::SetPollInterval(float seconds) {
    m_pollIntervalSec = std::clamp(seconds, 0.01f, 10.0f);
}

void AssetHotReloader::ClearWatches() {
    m_watchedDirs.clear();
    m_watchedFiles.clear();
}

bool AssetHotReloader::TryStatFile(
    const std::string& path,
    std::filesystem::file_time_type& outTime,
    uintmax_t& outSize) const {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || !std::filesystem::is_regular_file(path, ec)) {
        return false;
    }
    outTime = std::filesystem::last_write_time(path, ec);
    if (ec) {
        return false;
    }
    outSize = std::filesystem::file_size(path, ec);
    if (ec) {
        outSize = 0;
    }
    return true;
}

void AssetHotReloader::WatchFile(const std::string& path, HotReloadAssetType type) {
    if (path.empty()) {
        return;
    }
    const std::string norm = NormalizePath(path);
    const HotReloadAssetType resolvedType =
        (type == HotReloadAssetType::Unknown) ? InferAssetType(norm) : type;
    if (resolvedType == HotReloadAssetType::Unknown) {
        return;
    }

    for (const auto& wf : m_watchedFiles) {
        if (wf.path == norm) {
            return;
        }
    }

    WatchedFile entry;
    entry.path = norm;
    entry.type = resolvedType;
    entry.hasStat = TryStatFile(norm, entry.lastWriteTime, entry.fileSize);
    m_watchedFiles.push_back(std::move(entry));
}

void AssetHotReloader::ScanDirectory(const WatchedDirectory& dir) {
    std::error_code ec;
    if (!std::filesystem::exists(dir.path, ec) || !std::filesystem::is_directory(dir.path, ec)) {
        return;
    }

    auto processEntry = [&](const std::filesystem::directory_entry& de) {
        std::error_code fec;
        if (!de.is_regular_file(fec)) {
            return;
        }
        const std::string p = de.path().string();
        const HotReloadAssetType type = InferAssetType(p);
        if (type != HotReloadAssetType::Unknown) {
            WatchFile(p, type);
        }
    };

    if (dir.recursive) {
        for (const auto& de : std::filesystem::recursive_directory_iterator(dir.path, ec)) {
            processEntry(de);
        }
    } else {
        for (const auto& de : std::filesystem::directory_iterator(dir.path, ec)) {
            processEntry(de);
        }
    }
}

void AssetHotReloader::WatchDirectory(const std::string& directory, bool recursive) {
    if (directory.empty()) {
        return;
    }
    const std::string norm = NormalizePath(directory);
    for (const auto& wd : m_watchedDirs) {
        if (wd.path == norm) {
            return;
        }
    }
    WatchedDirectory wd{norm, recursive};
    m_watchedDirs.push_back(wd);
    ScanDirectory(wd);
}

void AssetHotReloader::RecordEvent(
    const std::string& path,
    HotReloadAssetType type,
    bool success,
    const std::string& message) {
    HotReloadEvent evt;
    evt.path = path;
    evt.type = type;
    evt.success = success;
    evt.message = message;
    evt.timestampSec = m_elapsedSec;

    if (m_events.size() >= kMaxHotReloadEvents) {
        m_events.erase(m_events.begin());
    }
    m_events.push_back(evt);

    if (m_callback) {
        m_callback(evt);
    }
}

bool AssetHotReloader::ForceReloadFile(const std::string& path, std::string* outError) {
    const std::string norm = NormalizePath(path);
    const HotReloadAssetType type = InferAssetType(norm);
    std::string err;
    bool ok = false;

    switch (type) {
    case HotReloadAssetType::Material:
        if (m_materials) {
            ok = m_materials->ReloadByPath(norm, &err);
        } else {
            err = "MaterialManager is not bound";
        }
        break;
    case HotReloadAssetType::GltfModel:
        if (m_gltf) {
            ok = m_gltf->ReloadByPath(norm, &err);
        } else {
            err = "GltfLoader is not bound";
        }
        break;
    case HotReloadAssetType::AudioClip:
        if (m_audio) {
            ok = m_audio->ReloadByPath(norm, &err);
        } else {
            err = "AudioEngine is not bound";
        }
        break;
    case HotReloadAssetType::Unknown:
        err = "Unsupported hot-reload file type: " + norm;
        break;
    }

    // Update cached stat so polling does not re-trigger on the same timestamp
    for (auto& wf : m_watchedFiles) {
        if (wf.path == norm) {
            wf.hasStat = TryStatFile(norm, wf.lastWriteTime, wf.fileSize);
            break;
        }
    }

    if (ok) {
        const std::string msg = "Reloaded " + std::filesystem::path(norm).filename().string();
        TUNGSTEN_LOG_INFO("HotReload", "{}", msg);
        RecordEvent(norm, type, true, msg);
    } else {
        if (err.empty()) {
            err = "Reload failed for " + norm;
        }
        if (outError) {
            *outError = err;
        }
        TUNGSTEN_LOG_WARN("HotReload", "{}", err);
        RecordEvent(norm, type, false, err);
    }
    return ok;
}

size_t AssetHotReloader::ForceReloadAll() {
    size_t reloaded = 0;
    for (const auto& wf : m_watchedFiles) {
        if (ForceReloadFile(wf.path)) {
            ++reloaded;
        }
    }
    return reloaded;
}

size_t AssetHotReloader::Poll(float deltaSeconds) {
    m_elapsedSec += std::max(0.0f, deltaSeconds);
    if (!m_enabled) {
        return 0;
    }

    m_pollAccumSec += std::max(0.0f, deltaSeconds);
    if (m_pollAccumSec < m_pollIntervalSec) {
        return 0;
    }
    m_pollAccumSec = 0.0f;

    for (const auto& wd : m_watchedDirs) {
        ScanDirectory(wd);
    }

    std::vector<std::string> changedPaths;
    for (auto& wf : m_watchedFiles) {
        std::filesystem::file_time_type curTime{};
        uintmax_t curSize = 0;
        if (!TryStatFile(wf.path, curTime, curSize)) {
            continue;
        }
        if (!wf.hasStat) {
            wf.lastWriteTime = curTime;
            wf.fileSize = curSize;
            wf.hasStat = true;
            continue;
        }
        if (curTime != wf.lastWriteTime || curSize != wf.fileSize) {
            wf.lastWriteTime = curTime;
            wf.fileSize = curSize;
            changedPaths.push_back(wf.path);
        }
    }

    size_t attempts = 0;
    for (const auto& path : changedPaths) {
        ForceReloadFile(path);
        ++attempts;
    }
    return attempts;
}

} // namespace tungsten
