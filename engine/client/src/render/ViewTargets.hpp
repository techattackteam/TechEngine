#pragma once

#include <TechEngine/client/render/ImGuiHook.hpp>
#include <TechEngine/client/render/RenderView.hpp>
#include <TechEngine/core/renderer/AntiAliasing.hpp>

#include <render/device/RenderExtent.hpp>
#include <render/device/RenderHandle.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <system_error>
#include <vector>

namespace TechEngine {
    class IRenderDevice;

    struct ViewTarget {
        std::uint64_t token = 0;
        RenderExtent extent;
        // Of hdrColor and depth. The display texture always has one.
        int samples = 1;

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

        // The counts both view formats support, in rising order. Asked once, because the GL device queries the driver and
        // allocates on every supportsSampleCount.
        std::vector<int> m_supportedSamples;
        // Indexed by AntiAliasing's value.
        std::array<bool, ANTI_ALIASING_COUNT> m_warnedSettings{};

    public:
        ViewTargets() = default;

        ViewTargets(const ViewTargets&) = delete;

        ViewTargets& operator=(const ViewTargets&) = delete;

        ViewTargets(ViewTargets&&) = delete;

        ViewTargets& operator=(ViewTargets&&) = delete;

        void initialize(IRenderDevice& device);

        // Returns the first creation failure; a view that failed has no target until a later update succeeds.
        std::error_code update(std::span<const ViewRequest> requests, AntiAliasing antiAliasing);

        // A zero extent, such as a minimized window's, frees the window's target. A failure leaves none until a later update succeeds.
        std::error_code updateWindowTarget(const RenderExtent& extent, AntiAliasing antiAliasing);

        const ViewTarget* findTarget(std::uint64_t token) const;

        // Null while the window has no target.
        const ViewTarget* getWindowTarget() const;

        void collectImGuiTextures(std::vector<ImGuiViewTexture>& out) const;

        void shutdown();

        // The smallest supported count at or above the setting's, or the largest supported when none is. `supported` is in rising order.
        static int selectSamples(AntiAliasing antiAliasing, std::span<const int> supported);

    private:
        int chooseSamples(AntiAliasing antiAliasing);

        std::error_code createTarget(std::uint64_t token, const RenderExtent& extent, int samples, bool display, ViewTarget& out) const;

        void destroyTarget(ViewTarget& target) const;
    };
}
