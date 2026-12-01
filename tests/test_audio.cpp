#include "engine/audio/AudioEngine.h"
#include "engine/core/Vfs.h"
#include "engine/core/Math.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/ecs/World.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort();                                                        \
        }                                                                        \
    } while (0)

using namespace tungsten;

namespace {

double ComputeRms(const std::vector<float>& samples, size_t skipFrames, uint32_t channels) {
    const size_t startIdx = skipFrames * channels;
    if (samples.size() <= startIdx) {
        return 0.0;
    }
    double sumSq = 0.0;
    const size_t count = samples.size() - startIdx;
    for (size_t i = startIdx; i < samples.size(); ++i) {
        const double v = samples[i];
        sumSq += v * v;
    }
    return std::sqrt(sumSq / static_cast<double>(count));
}

double MeasureSourceRmsAtDistance(const Vec3& sourcePos) {
    VirtualFileSystem vfs;
    vfs.Mount("res", "", 0, std::make_shared<PhysicalMount>(TUNGSTEN_SOURCE_DIR "/assets", true));
    AudioEngine audio;
    AudioConfig cfg;
    cfg.vfs = &vfs;
    cfg.preferNoDevice = true;
    cfg.channels = 2;
    cfg.sampleRate = 48000;
    CHECK(audio.Initialize(cfg));
    CHECK(audio.IsNoDevice());

    auto beaconClip = audio.LoadClip("res://audio/ambient_beacon.wav");
    CHECK(beaconClip.IsValid());

    World world;
    Entity listener = world.CreateEntity("Listener");
    world.AddComponent<TransformComponent>(listener).Teleport(Vec3{0.0f, 0.0f, 0.0f}, QuatIdentity());
    world.AddComponent<AudioListenerComponent>(listener);

    Entity src = world.CreateEntity("Beacon");
    world.AddComponent<TransformComponent>(src).Teleport(sourcePos, QuatIdentity());
    auto& sc = world.AddComponent<AudioSourceComponent>(src);
    sc.clip = beaconClip;
    sc.spatial = true;
    sc.loop = true;
    sc.playOnAwake = true;
    sc.volume = 1.0f;
    sc.minDistance = 1.0f;
    sc.maxDistance = 50.0f;
    sc.rolloff = 1.5f;

    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
    audio.Update(world);
    CHECK(sc.isPlaying);
    CHECK(audio.GetActiveSourceCount() == 1);

    constexpr uint64_t totalFrames = 8192;
    std::vector<float> pcm(totalFrames * 2, 0.0f);
    CHECK(audio.ReadMixedFrames(pcm.data(), totalFrames));

    world.Clear();
    beaconClip.Reset();
    audio.Shutdown();

    // Skip initial frames so gain smoothing stabilizes cleanly
    return ComputeRms(pcm, 2048, 2);
}

} // namespace

int main() {
    // 1. Clip deduplication and 2D one-shot mixing
    {
        // Read the fixture through a physical mount, then decode it using only a memory mount.
        const PhysicalMount fixtures(TUNGSTEN_SOURCE_DIR "/assets", true);
        auto jump = fixtures.ReadAllBytes("audio/jump.wav");
        CHECK(jump);
        VirtualFileSystem vfs;
        vfs.Mount("res", "", 0, std::make_shared<MemoryMount>(
            std::vector<std::pair<std::string, std::vector<uint8_t>>>{{"audio/jump.wav", std::move(*jump)}}, true));
        AudioEngine audio;
        AudioConfig cfg;
        cfg.vfs = &vfs;
        cfg.preferNoDevice = true;
        cfg.channels = 2;
        cfg.sampleRate = 48000;
        CHECK(audio.Initialize(cfg));

        const std::string jumpPath = "res://audio/jump.wav";
        auto c1 = audio.LoadClip(jumpPath);
        auto c2 = audio.LoadClip("res://audio/./jump.wav");
        CHECK(c1.IsValid() && c2.IsValid());
        CHECK(c1.SlotIndex() == c2.SlotIndex());
        CHECK(c1.RefCount() == 2);

        CHECK(audio.PlayOneShot2D(c1, 1.0f, 1.0f));
        CHECK(audio.GetActiveOneShotCount() >= 1);

        std::vector<float> buf(4096 * 2, 0.0f);
        CHECK(audio.ReadMixedFrames(buf.data(), 4096));
        const double rms = ComputeRms(buf, 256, 2);
        CHECK(rms > 0.005);

        CHECK(audio.PlayOneShot3D(c1, Vec3{0.0f, 0.0f, -2.0f}));
        c1.Reset();
        c2.Reset();
        audio.Shutdown();
    }

    // 2. 3D spatial distance attenuation check
    const double nearRms = MeasureSourceRmsAtDistance(Vec3{1.5f, 0.0f, 0.0f});
    const double farRms = MeasureSourceRmsAtDistance(Vec3{16.0f, 0.0f, 0.0f});
    std::printf("test_audio: 2D+3D nearRms=%.6f, farRms=%.6f\n", nearRms, farRms);
    CHECK(nearRms > 0.01);
    CHECK(farRms > 1e-5);
    CHECK(nearRms > farRms * 2.5);

    std::printf("test_audio: ALL CHECKS PASSED\n");
    return 0;
}
