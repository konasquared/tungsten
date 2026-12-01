#pragma once

#include <cstdint>
#include <string>

namespace tungsten {

class VirtualFileSystem;

struct AudioClip {
    std::string name;
    std::string path;
    uint64_t version = 1;
};

struct AudioConfig {
    bool preferNoDevice = false;
    uint32_t sampleRate = 48000;
    uint32_t channels = 2;
    uint32_t oneShotPoolSize = 32;
    float masterVolume = 1.0f;
    VirtualFileSystem* vfs = nullptr;
};

} // namespace tungsten
