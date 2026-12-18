#include <TechEngine/base/diagnostics/Assert.hpp>

#include <ui/ImGuiBridge.hpp>

#include <imgui_impl_opengl3.h>

#include <utility>

namespace TechEngine {
    ImGuiBridge::ImGuiBridge(const RenderBackend backend) : m_backend(backend) {
        m_textures.UpdateTexFunc = backend == RenderBackend::Gl ? ImGui_ImplOpenGL3_UpdateTexture : updateNullTexture;
    }

    void ImGuiBridge::beginFrame() {
        const std::lock_guard lock{m_mutex};
        m_textures.PreNewFrame();
    }

    void ImGuiBridge::publish(ImDrawData& drawData) {
        const std::lock_guard lock{m_mutex};
        m_textures.QueueRequests(&drawData);
        m_snapshots[m_writeSlot].SnapUsingSwap(&drawData, ImGui::GetTime());
        std::swap(m_writeSlot, m_pendingSlot);
        m_hasPending = true;
    }

    void ImGuiBridge::start() {
        if (m_backend == RenderBackend::Null) {
            // Without this flag main's first NewFrame asserts that the font atlas was never built.
            ImGuiIO& io = ImGui::GetIO();
            io.BackendRendererName = "techengine_null";
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            return;
        }
        const bool initialized = ImGui_ImplOpenGL3_Init("#version 460");
        TE_CHECK(initialized, "imgui_impl_opengl3 failed to initialize");
        const bool created = ImGui_ImplOpenGL3_CreateDeviceObjects();
        TE_CHECK(created, "imgui_impl_opengl3 failed to create its device objects");
    }

    void ImGuiBridge::draw(const std::span<const ImGuiViewTexture> viewTextures) {
        {
            const std::lock_guard lock{m_mutex};
            if (m_hasPending) {
                std::swap(m_drawSlot, m_pendingSlot);
                m_hasPending = false;
                m_drawSlotFilled = true;
            }
            if (!m_drawSlotFilled) {
                return;
            }
            m_textures.ProcessRequests(&m_snapshots[m_drawSlot].DrawData);
        }
        ImDrawData& drawData = m_snapshots[m_drawSlot].DrawData;
        m_viewTextureSwap.apply(drawData, viewTextures);
        if (m_backend == RenderBackend::Gl) {
            ImGui_ImplOpenGL3_RenderDrawData(&drawData);
        }
        m_viewTextureSwap.restore();
    }

    void ImGuiBridge::stop() {
        const std::lock_guard lock{m_mutex};
        m_textures.Shutdown();
        for (ImDrawDataSnapshot& snapshot: m_snapshots) {
            snapshot.Clear();
        }
        m_hasPending = false;
        m_drawSlotFilled = false;
        if (m_backend == RenderBackend::Null) {
            for (ImTextureData* texture: ImGui::GetPlatformIO().Textures) {
                if (texture->RefCount == 1) {
                    texture->SetTexID(ImTextureID_Invalid);
                    texture->SetStatus(ImTextureStatus_Destroyed);
                }
            }
            ImGuiIO& io = ImGui::GetIO();
            io.BackendRendererName = nullptr;
            io.BackendFlags &= ~ImGuiBackendFlags_RendererHasTextures;
            return;
        }
        ImGui_ImplOpenGL3_Shutdown();
    }

    void ImGuiBridge::updateNullTexture(ImTextureData* texture) {
        if (texture->Status == ImTextureStatus_WantCreate) {
            texture->SetTexID(static_cast<ImTextureID>(texture->UniqueID) + 1);
            texture->SetStatus(ImTextureStatus_OK);
        } else if (texture->Status == ImTextureStatus_WantUpdates) {
            texture->SetStatus(ImTextureStatus_OK);
        } else if (texture->Status == ImTextureStatus_WantDestroy && texture->UnusedFrames > 0) {
            texture->SetTexID(ImTextureID_Invalid);
            texture->SetStatus(ImTextureStatus_Destroyed);
        }
    }
}
