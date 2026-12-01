#include "engine/core/HotReloader.h"

#include "engine/audio/AudioEngine.h"
#include "engine/core/Log.h"
#include "engine/core/Vfs.h"
#include "engine/render/GltfLoader.h"
#include "engine/render/MaterialManager.h"
#include "engine/scripting/ScriptSystem.h"

#include <algorithm>
#include <cctype>

namespace tungsten {

namespace {

constexpr size_t kMaxHotReloadEvents = 256;

std::string ToLowerExt(const std::string& path) {
    std::string ext = VirtualPathExtension(path);
    for (char& ch : ext) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return ext;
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
    if (ext == ".luau" || ext == ".lua") {
        return HotReloadAssetType::Script;
    }
    return HotReloadAssetType::Unknown;
}

void AssetHotReloader::BindSubsystems(MaterialManager* materials, GltfLoader* gltf, AudioEngine* audio,
                                     VirtualFileSystem* vfs, ScriptSystem* scripts) {
    m_vfs = vfs;
    m_materials = materials;
    m_gltf = gltf;
    m_audio = audio;
    m_scripts = scripts;
}

void AssetHotReloader::SetPollInterval(float seconds) {
    m_pollIntervalSec = std::clamp(seconds, 0.01f, 10.0f);
}

void AssetHotReloader::ClearWatches() {
    m_watchedDirs.clear();
    m_watchedFiles.clear();
}

bool AssetHotReloader::TryStatFile(const std::string& path, int64_t& outTime, uint64_t& outSize) const {
    const auto stat = m_vfs ? m_vfs->Stat(path) : VfsStat{};
    if (!stat.exists || stat.isDirectory) {
        return false;
    }
    outTime = stat.lastWriteTimeNs;
    outSize = stat.sizeBytes;
    return true;
}

void AssetHotReloader::WatchFile(const std::string& path, HotReloadAssetType type) {
    const auto normalized = NormalizeVirtualPath(path);
    if (!normalized) {
        return;
    }
    const auto& norm = *normalized;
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
    if (!m_vfs) {
        return;
    }
    for (const auto& entry : m_vfs->ListDir(dir.path, dir.recursive)) {
        if (!entry.isDirectory) {
            WatchFile(entry.virtualPath);
        }
    }
}

void AssetHotReloader::WatchDirectory(const std::string& directory, bool recursive) {
    const auto normalized = NormalizeVirtualPath(directory);
    if (!normalized) {
        return;
    }
    const auto& norm = *normalized;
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
    const std::string norm = NormalizeVirtualPath(path).value_or(path);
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
    case HotReloadAssetType::Script:
        if (m_scripts) {
            ok = m_scripts->ReloadByPath(norm, &err);
        } else {
            err = "ScriptSystem is not bound";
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
        const std::string msg = "Reloaded " + VirtualPathFilename(norm);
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
        int64_t curTime{};
        uint64_t curSize = 0;
        if (!TryStatFile(wf.path, curTime, curSize)) {
            if (wf.type == HotReloadAssetType::Script) {
                wf.hasStat = false;
            }
            continue;
        }
        if (!wf.hasStat) {
            wf.lastWriteTime = curTime;
            wf.fileSize = curSize;
            wf.hasStat = true;
            if (wf.type == HotReloadAssetType::Script) {
                changedPaths.push_back(wf.path);
            }
        } else if (curTime != wf.lastWriteTime || curSize != wf.fileSize) {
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
