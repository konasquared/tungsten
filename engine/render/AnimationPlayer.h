#pragma once

#include "engine/core/Math.h"

#include <utils/Entity.h>

#include <optional>
#include <string>
#include <vector>

namespace filament {
class TransformManager;
namespace gltfio {
class Animator;
class FilamentInstance;
} // namespace gltfio
} // namespace filament

namespace tungsten {

struct AnimationComponent;

class AnimationPlayer {
public:
    void Initialize(filament::TransformManager& transforms, filament::gltfio::FilamentInstance& instance);
    void Reset();
    void Update(const AnimationComponent* settings, float dt);

private:
    struct Clip {
        size_t index;
        float time = 0.0f;
        float speed = 1.0f;
        bool loop = true;
    };

    void Advance(Clip& clip, float dt) const;
    void Sample(const std::optional<Clip>& clip);
    void Capture(std::vector<Mat4>& pose) const;
    void Blend(float alpha);

    filament::TransformManager* m_transforms = nullptr;
    filament::gltfio::Animator* m_animator = nullptr;
    std::vector<utils::Entity> m_nodes;
    std::vector<Mat4> m_bindPose;
    std::vector<Mat4> m_outgoingPose;
    std::optional<Clip> m_current;
    std::optional<Clip> m_outgoing;
    std::string m_requestedClip;
    uint32_t m_restart = 0;
    float m_blendDuration = 0.0f;
    float m_blendTime = 0.0f;
    bool m_needsSample = true;
};

} // namespace tungsten
