#include "engine/render/AnimationPlayer.h"

#include "engine/ecs/Components.h"

#include <filament/TransformManager.h>
#include <gltfio/Animator.h>

#include <charconv>
#include <string_view>

namespace tungsten {

namespace {

std::optional<size_t> FindClip(const filament::gltfio::Animator& animator, std::string_view name) {
    if (name.empty()) {
        return std::nullopt;
    }
    for (size_t i = 0; i < animator.getAnimationCount(); ++i) {
        if (name == animator.getAnimationName(i)) {
            return i;
        }
    }
    if (name.front() == '#') {
        size_t index = 0;
        const auto end = name.data() + name.size();
        const auto result = std::from_chars(name.data() + 1, end, index);
        if (result.ec == std::errc{} && result.ptr == end && index < animator.getAnimationCount()) {
            return index;
        }
    }
    return std::nullopt;
}

} // namespace

void AnimationPlayer::Initialize(
    filament::TransformManager& transforms, filament::gltfio::FilamentInstance& instance) {
    m_transforms = &transforms;
    m_animator = instance.getAnimator();
    if (!m_animator || m_animator->getAnimationCount() == 0) {
        return;
    }
    for (size_t i = 0; i < instance.getEntityCount(); ++i) {
        const auto node = instance.getEntities()[i];
        if (node != instance.getRoot() && transforms.getInstance(node)) {
            m_nodes.push_back(node);
        }
    }
    Capture(m_bindPose);
}

void AnimationPlayer::Reset() {
    m_requestedClip.clear();
    m_current.reset();
    m_outgoing.reset();
    m_blendDuration = 0.0f;
    m_needsSample = true;
}

void AnimationPlayer::Advance(Clip& clip, float dt) const {
    const float duration = m_animator->getAnimationDuration(clip.index);
    const double time = clip.time + static_cast<double>(dt) * clip.speed;
    if (duration <= 0.0f) {
        clip.time = 0.0f;
    } else if (clip.loop) {
        clip.time = static_cast<float>(std::fmod(time, duration));
    } else {
        clip.time = static_cast<float>(std::min(time, static_cast<double>(duration)));
    }
}

void AnimationPlayer::Sample(const std::optional<Clip>& clip) {
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        m_transforms->setTransform(m_transforms->getInstance(m_nodes[i]), m_bindPose[i]);
    }
    if (clip) {
        m_animator->applyAnimation(clip->index, clip->time);
    }
}

void AnimationPlayer::Capture(std::vector<Mat4>& pose) const {
    pose.resize(m_nodes.size());
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        pose[i] = m_transforms->getTransform(m_transforms->getInstance(m_nodes[i]));
    }
}

void AnimationPlayer::Blend(float alpha) {
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        const auto node = m_transforms->getInstance(m_nodes[i]);
        const Mat4 current = m_transforms->getTransform(node);
        const Mat4& previous = m_outgoingPose[i];
        if (current == previous) {
            continue;
        }
        if (alpha == 0.0f) {
            m_transforms->setTransform(node, previous);
            continue;
        }
        Vec3 fromPosition, toPosition, fromScale, toScale;
        Quat fromRotation, toRotation;
        const bool fromValid = DecomposeMatrix(previous, fromPosition, fromRotation, fromScale);
        const bool toValid = DecomposeMatrix(current, toPosition, toRotation, toScale);
        const Mat4 blended = fromValid && toValid
            ? ComposeMatrix(Lerp(fromPosition, toPosition, alpha), Slerp(fromRotation, toRotation, alpha),
                            Lerp(fromScale, toScale, alpha))
            : previous * (1.0f - alpha) + current * alpha;
        m_transforms->setTransform(node, blended);
    }
}

void AnimationPlayer::Update(const AnimationComponent* settings, float dt) {
    if (!m_animator) {
        return;
    }

    const std::string_view clip = settings ? std::string_view(settings->clip) : std::string_view{};
    const uint32_t restart = settings ? settings->restart : 0;
    const bool changed = clip != m_requestedClip || restart != m_restart;
    if (changed) {
        const auto next = FindClip(*m_animator, clip);
        const float blend = settings ? settings->blendSeconds : 0.0f;
        if (!m_needsSample && next && (m_current || m_blendDuration > 0.0f) && blend > 0.0f && dt > 0.0f) {
            if (m_blendDuration > 0.0f) {
                // Continue from the displayed pose when a transition is interrupted.
                Capture(m_outgoingPose);
                m_outgoing.reset();
            } else {
                m_outgoing = m_current;
            }
            m_blendDuration = blend;
            m_blendTime = 0.0f;
        } else {
            m_blendDuration = 0.0f;
            m_outgoing.reset();
        }
        m_current.reset();
        if (next) {
            m_current = Clip{*next};
        }
        m_requestedClip = clip;
        m_restart = restart;
    }

    float previousTime = 0.0f;
    if (m_current) {
        m_current->speed = settings->speed;
        m_current->loop = settings->loop;
        previousTime = m_current->time;
        if (!changed && !m_needsSample) {
            Advance(*m_current, dt);
        }
    }
    if (!changed && !m_needsSample && (dt == 0.0f || m_blendDuration == 0.0f) &&
        (!m_current || previousTime == m_current->time)) {
        return;
    }

    if (m_blendDuration > 0.0f) {
        if (!changed) {
            m_blendTime += dt;
        }
        if (m_blendTime >= m_blendDuration) {
            m_blendDuration = 0.0f;
            m_outgoing.reset();
        } else if (m_outgoing) {
            if (!changed) {
                Advance(*m_outgoing, dt);
            }
            Sample(m_outgoing);
            Capture(m_outgoingPose);
        }
    }

    Sample(m_current);
    if (m_blendDuration > 0.0f) {
        Blend(m_blendTime / m_blendDuration);
    }
    m_animator->updateBoneMatrices();
    m_needsSample = false;
}

} // namespace tungsten
