#pragma once

#include <TechEngine/client/render/ImGuiHook.hpp>
#include <TechEngine/client/render/RenderView.hpp>

#include <render/device/RenderExtent.hpp>
#include <render/device/RenderHandle.hpp>

#include <cstdint>
#include <span>
#include <system_error>
#include <vector>

namespace TechEngine {
    class IRenderDevice;

    struct ViewTarget {
        std::uint64_t token = 0;
        RenderExtent extent;

        // Rgba16F, resident, so the final pass reads it through its bindless handle.
        TextureHandle hdrColor;
        TextureHandle depth;
        RenderTargetHandle hdrTarget;

        // Rgba8. Both are null for the window's target, whose final pass writes the window itself.
        TextureHandle displayColor;
        RenderTargetHandle displayTarget;
    };

    class ViewTargets {
    private:
        std::vector<ViewTarget> m_targets;
        ViewTarget m_window;
        IRenderDevice* m_device = nullptr;

    public:
        ViewTargets() = default;

        ViewTargets(const ViewTargets&) = delete;

        ViewTargets& operator=(const ViewTargets&) = delete;

        ViewTargets(ViewTargets&&) = delete;

        ViewTargets& operator=(ViewTargets&&) = delete;

        void initialize(IRenderDevice& device);

        // Returns the first creation failure; a view that failed has no target until a later update succeeds.
        std::error_code update(std::span<const ViewRequest> requests);

        // A zero extent, such as a minimized window's, frees the window's target. A failure leaves none until a later resize succeeds.
        std::error_code resizeWindowTarget(const RenderExtent& extent);

        const ViewTarget* findTarget(std::uint64_t token) const;

        // Null while the window has no target.
        const ViewTarget* getWindowTarget() const;

        void collectImGuiTextures(std::vector<ImGuiViewTexture>& out) const;

        void shutdown();

    private:
        std::error_code createTarget(std::uint64_t token, const RenderExtent& extent, bool display, ViewTarget& out) const;

        void destroyTarget(ViewTarget& target) const;
    };
}
