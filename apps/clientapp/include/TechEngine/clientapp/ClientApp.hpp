#pragma once

#include <TechEngine/app/App.hpp>
#include <TechEngine/client/Client.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/ResourceUploadRecord.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace TechEngineTests {
    class ClientAppTestAccess;
}

namespace TechEngine {
    struct FrameExtractionOptions;
    struct RendererSettings;

    class ClientApp : public App {
        friend class TechEngineTests::ClientAppTestAccess;

    private:
        Client m_client;
        RenderBackend m_backend;
        std::string m_title;
        // Main thread only.
        bool m_pollNextUpdate = false;
        double m_waitTimeout = 0.0;
        // Simulation thread only.
        std::uint64_t m_packetSequence = 0;
        bool m_warnedNoCamera = false;
        std::vector<ResourceUploadRecord> m_uploadRecords;
        std::vector<FinishedUpload> m_finishedUploads;

    public:
        ClientApp(Role role, std::string title, RenderBackend backend);

        ~ClientApp() override = default;

    protected:
        ResourceHandle<RendererSettings> m_rendererSettingsHandle;

        // The ImGui hook must outlive the client session.
        void startClient(ImGuiHook* imguiHook = nullptr);

        // Never throws, unlike shutdown(), so a subclass destructor can end the session before its ImGui hook dies.
        void stopClient();

        GLFWwindow* nativeWindow() const;

        RenderBackend getRenderBackend() const;

        void detachInput();

        // A close the render thread caused cannot be cancelled: shouldClose() stays true.
        void cancelClose();

        // Applied at once, so a caller that runs after mainThreadUpdate() is not one wake behind.
        void setTitle(std::string title);

        // Main thread only.
        void setViews(std::span<const ViewRequest> views);

        std::error_code loadRendererSettings(ResourceId id);

        void publishFrame(const Scene& scene, const SimulationContext& simulation) override;

        // Simulation thread only.
        virtual void describeFrameExtraction(FrameExtractionOptions& out) const;

        void simulationShutdown() override;

        void mainThreadUpdate() override;

        // Main thread only. Another thread wakes main through wakeMainThread(). With no time, the next update polls;
        // with one, it waits at most that long for an event, then runs anyway. Of two times, the sooner holds.
        void requestMainFrame(double withinSeconds = 0.0);

        void wakeMainThread() override;

        bool renderTiming(RenderTiming& out) const override;

        void shutdown() override;

        bool shouldClose() const override;

    private:
        void exchangeUploads();

        void collectFinishedUploads();
    };
}
