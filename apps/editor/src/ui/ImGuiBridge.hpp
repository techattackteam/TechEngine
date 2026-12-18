#pragma once

#include <TechEngine/client/render/ImGuiHook.hpp>
#include <TechEngine/client/render/RenderBackend.hpp>

#include <ui/ViewTextureSwap.hpp>

#include <imgui.h>
#include <imgui_threaded_rendering.h>

#include <array>
#include <cstddef>
#include <mutex>
#include <span>

namespace TechEngine {
    class ImGuiBridge final : public ImGuiHook {
    private:
        RenderBackend m_backend;
        std::mutex m_mutex;
        // Render keeps drawing its slot while main may publish twice, so two slots are not enough.
        std::array<ImDrawDataSnapshot, 3> m_snapshots;
        // Every swap takes the lock; only render reads m_drawSlot outside it, because only render swaps it.
        std::size_t m_writeSlot = 0;
        std::size_t m_pendingSlot = 1;
        std::size_t m_drawSlot = 2;
        bool m_hasPending = false;
        bool m_drawSlotFilled = false;
        ImTextureQueue m_textures;
        // Render thread only.
        ViewTextureSwap m_viewTextureSwap;

    public:
        explicit ImGuiBridge(RenderBackend backend);

        void beginFrame();

        void publish(ImDrawData& drawData);

        void start() override;

        void draw(std::span<const ImGuiViewTexture> viewTextures) override;

        void stop() override;

    private:
        // ImTextureQueue calls it through a plain function pointer, so it cannot be bound to an instance.
        static void updateNullTexture(ImTextureData* texture);
    };
}
