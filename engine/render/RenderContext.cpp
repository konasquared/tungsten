#include "engine/render/RenderContext.h"

#include "engine/core/Log.h"
#include "engine/render/SdlVulkanPlatform.h"

#include <SDL3/SDL_vulkan.h>
#include <backend/PixelBufferDescriptor.h>
#include <filament/Camera.h>
#include <filament/ColorGrading.h>
#include <filament/Engine.h>
#include <filament/Fence.h>
#include <filament/Renderer.h>
#include <filament/Scene.h>
#include <filament/SwapChain.h>
#include <filament/ToneMapper.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <utils/EntityManager.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace tungsten {

RenderContext::RenderContext() = default;

RenderContext::~RenderContext() {
    Shutdown();
}

bool RenderContext::Initialize(const RenderConfig& config) {
    if (m_initialized) {
        Shutdown();
    }

    m_headless = config.headless;
    m_width = std::max(1u, config.width);
    m_height = std::max(1u, config.height);

    auto createEngineForBackend = [&](filament::backend::Backend backend) -> filament::Engine* {
        if (backend == filament::backend::Backend::VULKAN) {
            std::vector<std::string> exts;
            if (!m_headless && config.nativeWindow != nullptr) {
                Uint32 extCount = 0;
                const char* const* sdlExts = SDL_Vulkan_GetInstanceExtensions(&extCount);
                if (sdlExts) {
                    for (Uint32 i = 0; i < extCount; ++i) {
                        if (sdlExts[i] && std::strcmp(sdlExts[i], "VK_KHR_surface") != 0) {
                            exts.emplace_back(sdlExts[i]);
                        }
                    }
                }
            }
            m_vulkanPlatform = std::make_unique<SdlVulkanPlatform>(std::move(exts), m_width, m_height);
            return filament::Engine::Builder()
                .backend(backend)
                .platform(m_vulkanPlatform.get())
                .build();
        }
        return filament::Engine::Builder()
            .backend(backend)
            .build();
    };

    filament::backend::Backend chosen = config.backend;
    m_engine = createEngineForBackend(chosen);
    if (!m_engine && chosen != filament::backend::Backend::VULKAN) {
        TUNGSTEN_LOG_WARN(
            "Render",
            "Requested Filament backend ({}) unavailable on this build/platform; falling back to Vulkan.",
            static_cast<int>(chosen));
        chosen = filament::backend::Backend::VULKAN;
        m_engine = createEngineForBackend(chosen);
    }

    if (!m_engine) {
        TUNGSTEN_LOG_ERROR("Render", "Failed to create Filament Engine.");
        return false;
    }
    m_activeBackend = chosen;

    if (m_headless || config.nativeWindow == nullptr) {
        m_swapChain = m_engine->createSwapChain(m_width, m_height, filament::SwapChain::CONFIG_READABLE);
    } else {
        m_swapChain = m_engine->createSwapChain(config.nativeWindow, 0);
    }

    if (!m_swapChain) {
        TUNGSTEN_LOG_ERROR("Render", "Failed to create Filament SwapChain.");
        Shutdown();
        return false;
    }

    m_renderer = m_engine->createRenderer();
    m_scene = m_engine->createScene();
    m_view = m_engine->createView();

    m_cameraEntity = utils::EntityManager::get().create();
    m_camera = m_engine->createCamera(m_cameraEntity);

    m_view->setScene(m_scene);
    m_view->setCamera(m_camera);
    m_view->setViewport({0, 0, m_width, m_height});

    SetClearColor(Vec4{0.05f, 0.07f, 0.11f, 1.0f});

    const double aspect = static_cast<double>(m_width) / static_cast<double>(m_height);
    m_camera->setProjection(60.0, aspect, 0.1, 500.0, filament::Camera::Fov::VERTICAL);
    m_camera->setExposure(16.0f, 1.0f / 125.0f, 100.0f);

    m_refreshRate = config.refreshRate;
    RenderSettings effectiveSettings = config.settings;
    if (!config.vsync) {
        effectiveSettings.vsync = false;
    }
    ApplyRenderSettings(effectiveSettings);

    m_initialized = true;
    TUNGSTEN_LOG_INFO("Render", "Initialized Filament ({}, {}x{}, headless={})",
                      GetBackendName(), m_width, m_height, m_headless ? "true" : "false");
    return true;
}

void RenderContext::Shutdown() {
    if (m_engine) {
        if (m_view) {
            m_view->setScene(nullptr);
            m_view->setCamera(nullptr);
            m_view->setColorGrading(nullptr);
            m_engine->destroy(m_view);
            m_view = nullptr;
        }
        if (m_colorGrading) {
            m_engine->destroy(m_colorGrading);
            m_colorGrading = nullptr;
        }
        if (m_scene) {
            m_engine->destroy(m_scene);
            m_scene = nullptr;
        }
        if (m_renderer) {
            m_engine->destroy(m_renderer);
            m_renderer = nullptr;
        }
        if (m_swapChain) {
            m_engine->destroy(m_swapChain);
            m_swapChain = nullptr;
        }
        if (!m_cameraEntity.isNull()) {
            m_engine->destroyCameraComponent(m_cameraEntity);
            utils::EntityManager::get().destroy(m_cameraEntity);
            m_cameraEntity = {};
            m_camera = nullptr;
        }
        filament::Engine::destroy(&m_engine);
    }
    m_vulkanPlatform.reset();
    m_initialized = false;
    m_frameBegun = false;
}

void RenderContext::Resize(uint32_t width, uint32_t height) {
    m_width = std::max(1u, width);
    m_height = std::max(1u, height);
    if (m_vulkanPlatform) {
        m_vulkanPlatform->SetFallbackExtent(m_width, m_height);
    }
    if (m_view) {
        const ViewportRect vp = GetMainViewport();
        m_view->setViewport({vp.left, vp.bottom, vp.width, vp.height});
    }
}

bool RenderContext::RecreateSwapChain(void* nativeWindow, uint32_t width, uint32_t height) {
    if (!m_engine) {
        return false;
    }
    m_width = std::max(1u, width);
    m_height = std::max(1u, height);
    if (m_vulkanPlatform) {
        m_vulkanPlatform->SetFallbackExtent(m_width, m_height);
    }

    if (m_swapChain) {
        m_engine->destroy(m_swapChain);
        m_swapChain = nullptr;
    }

    if (m_headless || nativeWindow == nullptr) {
        m_swapChain = m_engine->createSwapChain(m_width, m_height, filament::SwapChain::CONFIG_READABLE);
    } else {
        m_swapChain = m_engine->createSwapChain(nativeWindow, 0);
    }

    if (!m_swapChain) {
        TUNGSTEN_LOG_ERROR("Render", "Failed to recreate SwapChain ({}x{})", m_width, m_height);
        return false;
    }

    if (m_view) {
        const ViewportRect vp = GetMainViewport();
        m_view->setViewport({vp.left, vp.bottom, vp.width, vp.height});
    }
    return true;
}

void RenderContext::SetMainViewport(const ViewportRect& rect) {
    m_customViewport = rect;
    m_hasCustomViewport = true;
    if (m_view) {
        const ViewportRect vp = GetMainViewport();
        m_view->setViewport({vp.left, vp.bottom, vp.width, vp.height});
    }
}

void RenderContext::ResetMainViewport() {
    m_hasCustomViewport = false;
    if (m_view) {
        m_view->setViewport({0, 0, m_width, m_height});
    }
}

ViewportRect RenderContext::GetMainViewport() const {
    if (!m_hasCustomViewport) {
        return ViewportRect{0, 0, m_width, m_height};
    }
    const int32_t maxW = static_cast<int32_t>(m_width);
    const int32_t maxH = static_cast<int32_t>(m_height);
    const int32_t clampedLeft = std::clamp(m_customViewport.left, 0, std::max(0, maxW - 1));
    const int32_t clampedBottom = std::clamp(m_customViewport.bottom, 0, std::max(0, maxH - 1));
    const uint32_t availW = static_cast<uint32_t>(std::max(1, maxW - clampedLeft));
    const uint32_t availH = static_cast<uint32_t>(std::max(1, maxH - clampedBottom));
    return ViewportRect{
        clampedLeft,
        clampedBottom,
        std::clamp(m_customViewport.width, 1u, availW),
        std::clamp(m_customViewport.height, 1u, availH)};
}

void RenderContext::SetClearColor(const Vec4& rgba) {
    m_clearColor = rgba;
    if (!m_renderer) {
        return;
    }
    filament::Renderer::ClearOptions clearOptions{};
    clearOptions.clearColor = {rgba.r, rgba.g, rgba.b, rgba.a};
    clearOptions.clear = true;
    clearOptions.discard = true;
    m_renderer->setClearOptions(clearOptions);
}

void RenderContext::ApplyRenderSettings(const RenderSettings& settings) {
    const bool toneMapperChanged = !m_colorGrading || (m_renderSettings.toneMapper != settings.toneMapper);
    m_renderSettings = settings;
    m_renderSettings.bloomStrength = std::clamp(m_renderSettings.bloomStrength, 0.0f, 1.0f);
    m_renderSettings.ambientOcclusionRadius = std::clamp(m_renderSettings.ambientOcclusionRadius, 0.05f, 10.0f);
    m_renderSettings.ambientOcclusionIntensity = std::clamp(m_renderSettings.ambientOcclusionIntensity, 0.0f, 4.0f);
    m_renderSettings.ambientOcclusionPower = std::clamp(m_renderSettings.ambientOcclusionPower, 0.1f, 4.0f);
    m_renderSettings.fogDistance = std::clamp(m_renderSettings.fogDistance, 0.0f, 1000.0f);
    m_renderSettings.fogDensity = std::clamp(m_renderSettings.fogDensity, 0.0f, 1.0f);
    m_renderSettings.fogMaximumOpacity = std::clamp(m_renderSettings.fogMaximumOpacity, 0.0f, 1.0f);
    m_renderSettings.fogHeightFalloff = std::clamp(m_renderSettings.fogHeightFalloff, 0.0f, 10.0f);
    m_renderSettings.fogInScatteringSize = std::clamp(m_renderSettings.fogInScatteringSize, -1.0f, 200.0f);
    if (m_renderSettings.textureAnisotropy <= 1) {
        m_renderSettings.textureAnisotropy = 1;
    } else if (m_renderSettings.textureAnisotropy <= 2) {
        m_renderSettings.textureAnisotropy = 2;
    } else if (m_renderSettings.textureAnisotropy <= 4) {
        m_renderSettings.textureAnisotropy = 4;
    } else if (m_renderSettings.textureAnisotropy <= 8) {
        m_renderSettings.textureAnisotropy = 8;
    } else {
        m_renderSettings.textureAnisotropy = 16;
    }
    if (m_renderSettings.msaaSampleCount <= 1) {
        m_renderSettings.msaaSampleCount = 1;
    } else if (m_renderSettings.msaaSampleCount <= 2) {
        m_renderSettings.msaaSampleCount = 2;
    } else if (m_renderSettings.msaaSampleCount <= 4) {
        m_renderSettings.msaaSampleCount = 4;
    } else {
        m_renderSettings.msaaSampleCount = 8;
    }

    if (m_engine && m_view) {
        if (toneMapperChanged) {
            filament::ColorGrading* nextColorGrading = nullptr;
            switch (m_renderSettings.toneMapper) {
            case ToneMapperMode::ACES: {
                filament::ACESToneMapper tm;
                nextColorGrading = filament::ColorGrading::Builder().toneMapper(&tm).build(*m_engine);
                break;
            }
            case ToneMapperMode::AgX: {
                filament::AgxToneMapper tm;
                nextColorGrading = filament::ColorGrading::Builder().toneMapper(&tm).build(*m_engine);
                break;
            }
            case ToneMapperMode::Filmic: {
                filament::FilmicToneMapper tm;
                nextColorGrading = filament::ColorGrading::Builder().toneMapper(&tm).build(*m_engine);
                break;
            }
            case ToneMapperMode::PBRNeutral: {
                filament::PBRNeutralToneMapper tm;
                nextColorGrading = filament::ColorGrading::Builder().toneMapper(&tm).build(*m_engine);
                break;
            }
            case ToneMapperMode::Linear: {
                filament::LinearToneMapper tm;
                nextColorGrading = filament::ColorGrading::Builder().toneMapper(&tm).build(*m_engine);
                break;
            }
            }

            if (nextColorGrading) {
                m_view->setColorGrading(nextColorGrading);
                if (m_colorGrading) {
                    m_engine->destroy(m_colorGrading);
                }
                m_colorGrading = nextColorGrading;
            }
        }

        m_view->setPostProcessingEnabled(m_renderSettings.postProcessingEnabled);

        m_view->setAntiAliasing(
            m_renderSettings.antiAliasing == AntiAliasingMode::FXAA
                ? filament::View::AntiAliasing::FXAA
                : filament::View::AntiAliasing::NONE);

        filament::View::MultiSampleAntiAliasingOptions msaa{};
        msaa.enabled = m_renderSettings.msaaEnabled;
        msaa.sampleCount = m_renderSettings.msaaSampleCount;
        m_view->setMultiSampleAntiAliasingOptions(msaa);

        m_view->setDithering(
            m_renderSettings.dithering == DitheringMode::Temporal
                ? filament::View::Dithering::TEMPORAL
                : filament::View::Dithering::NONE);

        filament::View::ShadowType shadowType = filament::View::ShadowType::PCF;
        switch (m_renderSettings.shadowType) {
        case ShadowTypeMode::PCF:  shadowType = filament::View::ShadowType::PCF; break;
        case ShadowTypeMode::VSM:  shadowType = filament::View::ShadowType::VSM; break;
        case ShadowTypeMode::DPCF: shadowType = filament::View::ShadowType::DPCF; break;
        case ShadowTypeMode::PCSS: shadowType = filament::View::ShadowType::PCSS; break;
        }
        m_view->setShadowType(shadowType);

        filament::View::BloomOptions bloom{};
        bloom.enabled = m_renderSettings.bloomEnabled;
        bloom.strength = m_renderSettings.bloomStrength;
        m_view->setBloomOptions(bloom);

        filament::View::AmbientOcclusionOptions ao{};
        ao.enabled = m_renderSettings.ambientOcclusionEnabled;
        ao.aoType = (m_renderSettings.ambientOcclusionMethod == AmbientOcclusionMethod::GTAO)
            ? filament::View::AmbientOcclusionOptions::AmbientOcclusionType::GTAO
            : filament::View::AmbientOcclusionOptions::AmbientOcclusionType::SAO;
        ao.radius = m_renderSettings.ambientOcclusionRadius;
        ao.intensity = m_renderSettings.ambientOcclusionIntensity;
        ao.power = m_renderSettings.ambientOcclusionPower;
        ao.bentNormals = m_renderSettings.ambientOcclusionBentNormals;
        ao.gtao.linearThickness = (m_renderSettings.ambientOcclusionMethod == AmbientOcclusionMethod::GTAO);
        // Mitigate grazing-angle SAO self-occlusion and 2-pixel strided blur striping on flat surfaces.
        ao.bias = 0.008f;
        ao.minHorizonAngleRad = 0.2f;
        ao.lowPassFilter = filament::QualityLevel::HIGH;
        ao.bilateralThreshold = 0.20f;
        switch (m_renderSettings.ambientOcclusionQuality) {
        case AmbientOcclusionQuality::Low:
            ao.quality = filament::QualityLevel::LOW;
            ao.resolution = 0.5f;
            ao.upsampling = filament::QualityLevel::LOW;
            ao.gtao.sampleSliceCount = 2;
            ao.gtao.sampleStepsPerSlice = 2;
            break;
        case AmbientOcclusionQuality::Medium:
            ao.quality = filament::QualityLevel::MEDIUM;
            ao.resolution = 0.5f;
            ao.upsampling = filament::QualityLevel::HIGH;
            ao.gtao.sampleSliceCount = 4;
            ao.gtao.sampleStepsPerSlice = 3;
            break;
        case AmbientOcclusionQuality::High:
            ao.quality = filament::QualityLevel::HIGH;
            ao.resolution = 1.0f;
            ao.upsampling = filament::QualityLevel::LOW;
            ao.gtao.sampleSliceCount = 6;
            ao.gtao.sampleStepsPerSlice = 4;
            break;
        case AmbientOcclusionQuality::Ultra:
            ao.quality = filament::QualityLevel::ULTRA;
            ao.resolution = 1.0f;
            ao.upsampling = filament::QualityLevel::HIGH;
            ao.gtao.sampleSliceCount = 8;
            ao.gtao.sampleStepsPerSlice = 6;
            break;
        }
        m_view->setAmbientOcclusionOptions(ao);

        filament::View::FogOptions fog{};
        fog.enabled = m_renderSettings.fogEnabled;
        fog.distance = m_renderSettings.fogDistance;
        fog.cutOffDistance = 1000.0f; // Keep distant skybox un-fogged
        fog.density = m_renderSettings.fogDensity;
        fog.maximumOpacity = m_renderSettings.fogMaximumOpacity;
        fog.height = 0.0f;
        fog.heightFalloff = m_renderSettings.fogHeightFalloff;
        fog.fogColorFromIbl = m_renderSettings.fogColorFromIbl;
        fog.color = m_renderSettings.fogColorFromIbl
            ? filament::LinearColor{1.0f, 1.0f, 1.0f}
            : filament::LinearColor{0.72f, 0.80f, 0.92f};
        fog.inScatteringStart = m_renderSettings.fogDistance;
        fog.inScatteringSize = m_renderSettings.fogInScatteringSize;
        m_view->setFogOptions(fog);
    }

    if (m_renderer) {
        filament::Renderer::DisplayInfo displayInfo{};
        displayInfo.refreshRate =
            (m_headless || !m_renderSettings.vsync) ? 0.0f : std::max(30.0f, m_refreshRate);
        m_renderer->setDisplayInfo(displayInfo);

        filament::Renderer::FrameRateOptions opts{};
        opts.interval = (m_headless || !m_renderSettings.vsync) ? 0 : 1;
        m_renderer->setFrameRateOptions(opts);
    }
}

bool RenderContext::BeginFrame() {
    if (!m_renderer || !m_swapChain) {
        return false;
    }
    m_frameBegun = m_renderer->beginFrame(m_swapChain);
    return m_frameBegun;
}

void RenderContext::RenderMainView() {
    if (m_frameBegun && m_renderer && m_view) {
        m_renderer->render(m_view);
    }
}

void RenderContext::RenderOverlayView(filament::View* overlayView) {
    if (m_frameBegun && m_renderer && overlayView) {
        m_renderer->render(overlayView);
    }
}

void RenderContext::EndFrame() {
    if (m_frameBegun && m_renderer) {
        m_renderer->endFrame();
        m_frameBegun = false;
    }
}

bool RenderContext::ReadPixels(uint32_t width, uint32_t height, std::vector<uint8_t>& outRgba) {
    if (!m_engine || !m_renderer || !m_swapChain || !m_view) {
        return false;
    }
    width = std::max(1u, width);
    height = std::max(1u, height);

    struct ReadbackState {
        std::vector<uint8_t> data;
        bool done = false;
    };

    auto state = std::make_shared<ReadbackState>();
    state->data.resize(static_cast<size_t>(width) * height * 4u, 0);

    auto* statePtr = new std::shared_ptr<ReadbackState>(state);
    filament::backend::PixelBufferDescriptor pbd(
        state->data.data(),
        state->data.size(),
        filament::backend::PixelDataFormat::RGBA,
        filament::backend::PixelDataType::UBYTE,
        [](void*, size_t, void* user) {
            auto* holder = static_cast<std::shared_ptr<ReadbackState>*>(user);
            if (holder && *holder) {
                (*holder)->done = true;
            }
            delete holder;
        },
        statePtr);

    bool began = false;
    for (int attempt = 0; attempt < 16; ++attempt) {
        if (m_renderer->beginFrame(m_swapChain)) {
            began = true;
            break;
        }
        m_engine->flushAndWait();
    }
    if (!began) {
        delete statePtr;
        return false;
    }

    m_renderer->render(m_view);
    m_renderer->readPixels(0, 0, width, height, std::move(pbd));
    m_renderer->endFrame();

    for (int i = 0; i < 8 && !state->done; ++i) {
        m_engine->flushAndWait();
        if (state->done) {
            break;
        }
        if (m_renderer->beginFrame(m_swapChain)) {
            m_renderer->render(m_view);
            m_renderer->endFrame();
        }
    }

    if (!state->done) {
        return false;
    }
    outRgba = std::move(state->data);
    return true;
}

const char* RenderContext::GetBackendName() const {
    switch (m_activeBackend) {
        case filament::backend::Backend::VULKAN: return "Vulkan";
        case filament::backend::Backend::OPENGL: return "OpenGL";
        case filament::backend::Backend::METAL:  return "Metal";
        case filament::backend::Backend::WEBGPU: return "WebGPU";
        case filament::backend::Backend::NOOP:   return "Noop";
        case filament::backend::Backend::DEFAULT:return "Default";
    }
    return "Unknown";
}

} // namespace tungsten
