#include <TechEngine/base/diagnostics/Log.hpp>

#include <render/ViewTargets.hpp>
#include <render/device/IRenderDevice.hpp>

#include <cstddef>

namespace TechEngine {
    void ViewTargets::initialize(IRenderDevice& device) {
        m_device = &device;
        for (const int count: {1, 2, 4, 8}) {
            const bool supportsColor = device.supportsSampleCount(GpuTextureFormat::Rgba16F, count);
            const bool supportsDepth = device.supportsSampleCount(GpuTextureFormat::Depth32F, count);
            if (supportsColor && supportsDepth) {
                m_supportedSamples.push_back(count);
            }
        }
    }

    std::error_code ViewTargets::update(const std::span<const ViewRequest> requests, const AntiAliasing antiAliasing) {
        for (std::size_t index = 0; index < m_targets.size();) {
            const ViewTarget& existing = m_targets[index];
            bool keep = false;
            for (const ViewRequest& request: requests) {
                if (request.token == existing.token && request.token != 0 && request.width > 0 && request.height > 0) {
                    keep = true;
                    break;
                }
            }
            if (keep) {
                index++;
                continue;
            }
            destroyTarget(m_targets[index]);
            m_targets.erase(m_targets.begin() + static_cast<std::ptrdiff_t>(index));
        }

        std::error_code firstError;
        for (const ViewRequest& request: requests) {
            if (request.token == 0 || request.width <= 0 || request.height <= 0) {
                continue;
            }
            const RenderExtent extent{request.width, request.height};
            const int samples = chooseSamples(request.overridesAntiAliasing ? request.antiAliasing : antiAliasing);
            std::size_t targetIndex = m_targets.size();
            for (std::size_t index = 0; index < m_targets.size(); index++) {
                ViewTarget& existing = m_targets[index];
                if (existing.token == request.token) {
                    targetIndex = index;
                    break;
                }
            }

            if (targetIndex == m_targets.size()) {
                ViewTarget target;
                const std::error_code createError = createTarget(request.token, extent, samples, true, target);
                if (createError) {
                    if (!firstError) {
                        firstError = createError;
                    }
                    continue;
                }
                m_targets.push_back(target);
            } else {
                ViewTarget& target = m_targets[targetIndex];
                if (target.extent.height == extent.height && target.extent.width == extent.width && target.samples == samples) {
                    continue;
                }
                destroyTarget(target);
                ViewTarget rebuilt;
                const std::error_code rebuildError = createTarget(request.token, extent, samples, true, rebuilt);
                if (rebuildError) {
                    m_targets.erase(m_targets.begin() + static_cast<std::ptrdiff_t>(targetIndex));
                    if (!firstError) {
                        firstError = rebuildError;
                    }
                    continue;
                }
                target = rebuilt;
            }
        }

        return firstError;
    }

    std::error_code ViewTargets::updateWindowTarget(const RenderExtent& extent, const AntiAliasing antiAliasing) {
        const int samples = chooseSamples(antiAliasing);
        const bool unchanged = m_window.hdrTarget.valid() && m_window.extent.width == extent.width && m_window.extent.height == extent.height && m_window.samples == samples;
        if (unchanged) {
            return {};
        }
        destroyTarget(m_window);
        if (extent.width <= 0 || extent.height <= 0) {
            return {};
        }
        return createTarget(0, extent, samples, false, m_window);
    }

    const ViewTarget* ViewTargets::findTarget(const std::uint64_t token) const {
        for (const ViewTarget& target: m_targets) {
            if (target.token == token) {
                return &target;
            }
        }
        return nullptr;
    }

    const ViewTarget* ViewTargets::getWindowTarget() const {
        return m_window.hdrTarget.valid() ? &m_window : nullptr;
    }

    void ViewTargets::collectImGuiTextures(std::vector<ImGuiViewTexture>& out) const {
        out.clear();
        if (m_device == nullptr) {
            return;
        }
        for (const ViewTarget& target: m_targets) {
            out.push_back(ImGuiViewTexture{
                .token = target.token,
                .nativeTexture = m_device->getNativeTexture(target.displayColor),
            });
        }
    }

    void ViewTargets::shutdown() {
        if (m_device == nullptr) {
            return;
        }
        for (ViewTarget& target: m_targets) {
            destroyTarget(target);
        }
        m_targets.clear();
        destroyTarget(m_window);
        m_supportedSamples.clear();
        m_warnedSettings = {};
        m_device = nullptr;
    }

    static int getRequestedSamples(const AntiAliasing antiAliasing) {
        if (antiAliasing == AntiAliasing::Off) {
            return 1;
        }
        if (antiAliasing == AntiAliasing::Msaa2x) {
            return 2;
        }
        if (antiAliasing == AntiAliasing::Msaa4x) {
            return 4;
        }
        if (antiAliasing == AntiAliasing::Msaa8x) {
            return 8;
        }
        return 1;
    }

    int ViewTargets::selectSamples(const AntiAliasing antiAliasing, const std::span<const int> supportedSamples) {
        const int requested = getRequestedSamples(antiAliasing);
        for (const int count: supportedSamples) {
            if (count >= requested) {
                return count;
            }
        }
        return supportedSamples.empty() ? 1 : supportedSamples.back();
    }

    int ViewTargets::chooseSamples(const AntiAliasing antiAliasing) {
        const int requested = getRequestedSamples(antiAliasing);
        const int samples = selectSamples(antiAliasing, m_supportedSamples);
        bool& warned = m_warnedSettings[static_cast<std::size_t>(antiAliasing)];
        if (samples != requested && !warned) {
            warned = true;
            TE_LOGGER_WARN("The GPU does not support {0}x MSAA for the view's formats, so {1}x is used", requested, samples);
        }
        return samples;
    }

    std::error_code ViewTargets::createTarget(const std::uint64_t token, const RenderExtent& extent, const int samples, const bool display, ViewTarget& out) const {
        out = ViewTarget{};
        const std::error_code hdrColorError = m_device->createTexture(TextureDescription{.width = extent.width, .height = extent.height, .format = GpuTextureFormat::Rgba16F, .samples = samples, .debugName = display ? "View HDR color" : "Window HDR color"}, out.hdrColor);
        if (hdrColorError) {
            return hdrColorError;
        }
        m_device->makeTextureResident(out.hdrColor);

        const std::error_code depthError = m_device->createTexture(TextureDescription{.width = extent.width, .height = extent.height, .format = GpuTextureFormat::Depth32F, .samples = samples, .debugName = display ? "View depth" : "Window depth"}, out.depth);
        if (depthError) {
            destroyTarget(out);
            return depthError;
        }
        const std::error_code hdrTargetError = m_device->createRenderTarget(RenderTargetDescription{out.hdrColor, out.depth}, out.hdrTarget);
        if (hdrTargetError) {
            destroyTarget(out);
            return hdrTargetError;
        }
        if (display) {
            const std::error_code displayColorError = m_device->createTexture(TextureDescription{.width = extent.width, .height = extent.height, .format = GpuTextureFormat::Rgba8, .debugName = "View display color"}, out.displayColor);
            if (displayColorError) {
                destroyTarget(out);
                return displayColorError;
            }
            const std::error_code displayTargetError = m_device->createRenderTarget(RenderTargetDescription{out.displayColor, TextureHandle{}}, out.displayTarget);
            if (displayTargetError) {
                destroyTarget(out);
                return displayTargetError;
            }
        }
        out.token = token;
        out.extent = extent;
        out.samples = samples;
        return {};
    }

    void ViewTargets::destroyTarget(ViewTarget& target) const {
        if (target.displayTarget.valid()) {
            m_device->destroyRenderTarget(target.displayTarget);
        }
        if (target.displayColor.valid()) {
            m_device->destroyTexture(target.displayColor);
        }
        if (target.hdrTarget.valid()) {
            m_device->destroyRenderTarget(target.hdrTarget);
        }
        if (target.depth.valid()) {
            m_device->destroyTexture(target.depth);
        }
        if (target.hdrColor.valid()) {
            m_device->destroyTexture(target.hdrColor);
        }
        target = ViewTarget{};
    }
}
