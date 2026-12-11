#include <render/ViewTargets.hpp>
#include <render/device/IRenderDevice.hpp>

#include <cstddef>

namespace TechEngine {
    void ViewTargets::initialize(IRenderDevice& device) {
        m_device = &device;
    }

    std::error_code ViewTargets::update(const std::span<const ViewRequest> requests) {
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
                const std::error_code createError = createTarget(request.token, extent, true, target);
                if (createError) {
                    if (!firstError) {
                        firstError = createError;
                    }
                    continue;
                }
                m_targets.push_back(target);
            } else {
                ViewTarget& target = m_targets[targetIndex];
                if (target.extent.height == extent.height && target.extent.width == extent.width) {
                    continue;
                }
                destroyTarget(target);
                ViewTarget resized;
                const std::error_code resizeError = createTarget(request.token, extent, true, resized);
                if (resizeError) {
                    m_targets.erase(m_targets.begin() + static_cast<std::ptrdiff_t>(targetIndex));
                    if (!firstError) {
                        firstError = resizeError;
                    }
                    continue;
                }
                target = resized;
            }
        }

        return firstError;
    }

    std::error_code ViewTargets::resizeWindowTarget(const RenderExtent& extent) {
        const bool unchanged = m_window.hdrTarget.valid() && m_window.extent.width == extent.width && m_window.extent.height == extent.height;
        if (unchanged) {
            return {};
        }
        destroyTarget(m_window);
        if (extent.width <= 0 || extent.height <= 0) {
            return {};
        }
        return createTarget(0, extent, false, m_window);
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
        m_device = nullptr;
    }

    std::error_code ViewTargets::createTarget(const std::uint64_t token, const RenderExtent& extent, const bool display, ViewTarget& out) const {
        out = ViewTarget{};
        const std::error_code hdrColorError = m_device->createTexture(TextureDescription{extent.width, extent.height, 1, GpuTextureFormat::Rgba16F}, out.hdrColor);
        if (hdrColorError) {
            return hdrColorError;
        }
        m_device->makeTextureResident(out.hdrColor);

        const std::error_code depthError = m_device->createTexture(TextureDescription{extent.width, extent.height, 1, GpuTextureFormat::Depth32F}, out.depth);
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
            const std::error_code displayColorError = m_device->createTexture(TextureDescription{extent.width, extent.height, 1, GpuTextureFormat::Rgba8}, out.displayColor);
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
