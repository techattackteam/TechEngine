#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/base/diagnostics/Profile.hpp>
#include <TechEngine/base/time/RateCounter.hpp>
#include <TechEngine/client/render/ImGuiHook.hpp>
#include <TechEngine/core/jobs/JobSystem.hpp>
#include <TechEngine/platform/input/InputBuffer.hpp>
#include <TechEngine/platform/window/Window.hpp>

#include "GlRequirements.hpp"
#include <render/FrameView.hpp>
#include <render/GpuCopies.hpp>
#include <render/PacketHistory.hpp>
#include <render/RenderThread.hpp>
#include <render/ViewTargets.hpp>

#include <glad/gl.h>

#include <chrono>
#include <exception>
#include <utility>
#include <vector>

namespace TechEngine {
    RenderThread::~RenderThread() {
        stop();
    }

    bool RenderThread::start(JobSystem& jobs, const Clock& clock, Window& window, const InputBuffer& input, std::function<void()> onFailure, ImGuiHook* imguiHook) {
        if (m_thread.joinable()) {
            return false;
        }
        m_mailbox.reset();
        m_uploads.reset();
        m_views.reset();
        {
            const std::lock_guard lock{m_timingMutex};
            m_timing = RenderTiming{};
        }
        try {
            m_thread = jobs.createDedicatedThread("TERender", ThreadRole::Dedicated, [this, &clock, &window, &input, imguiHook, notify = std::move(onFailure)](DedicatedThreadContext& context) {
                try {
                    threadMain(context, clock, window, input, imguiHook);
                } catch (...) {
                    if (notify) {
                        notify();
                    }
                    throw;
                }
            });
            const auto startup = m_thread.waitUntilReady();
            if (startup.status == ThreadStartupStatus::Ready) {
                return true;
            }
            if (startup.failure) {
                std::rethrow_exception(startup.failure);
            }
        } catch (const std::exception& error) {
            TE_LOGGER_ERROR("Render thread startup failed: {0}", error.what());
        } catch (...) {
            TE_LOGGER_ERROR("Render thread startup failed with a non-std exception");
        }
        stop();
        return false;
    }

    std::unique_ptr<FramePacket> RenderThread::acquirePacket() {
        return m_pool.acquire();
    }

    void RenderThread::publish(std::unique_ptr<FramePacket> packet) {
        m_mailbox.publish(std::move(packet));
    }

    void RenderThread::sendUploads(std::vector<ResourceUploadRecord>& records) {
        m_uploads.send(records);
    }

    void RenderThread::takeFinishedUploads(std::vector<FinishedUpload>& out) {
        m_uploads.takeFinished(out);
    }

    void RenderThread::setViews(const std::span<const ViewRequest> views) {
        m_views.write(views);
    }

    void RenderThread::setVSync(bool enabled) {
        m_vsync.store(enabled, std::memory_order_relaxed);
    }

    ThreadCompletionResult RenderThread::completion() const {
        return m_thread.completion();
    }

    RenderTiming RenderThread::timing() const {
        const std::lock_guard lock{m_timingMutex};
        return m_timing;
    }

    void RenderThread::stop() {
        m_thread.requestStop();
        m_thread.join();
        m_mailbox.reset();
        m_uploads.reset();
        m_views.reset();
    }

    void RenderThread::threadMain(const DedicatedThreadContext& context, const Clock& clock, Window& window, const InputBuffer& input, ImGuiHook* imguiHook) {
        bool contextClaimed = false;
        bool imguiStarted = false;
        GpuCopies copies;
        ViewTargets targets;
        std::exception_ptr failure;
        try {
            window.makeContextCurrent();
            contextClaimed = true;
            bool vsync = m_vsync.load(std::memory_order_relaxed);
            window.setVSync(vsync);
            const auto loader = window.processLoader();
            const int version = loader != nullptr ? gladLoadGL(loader) : 0;
            const GlSupport glSupport{
                .loadedVersion = version,
                .core46 = GLAD_GL_VERSION_4_6 != 0,
                .bindlessTextures = GLAD_GL_ARB_bindless_texture != 0,
            };
            if (meetsGlRequirements(glSupport) && !copies.initialize(m_device)) {
                m_renderer.initialize(m_device);
                PacketHistory history{m_pool};
                std::vector<ResourceUploadRecord> uploadRecords;
                std::vector<FinishedUpload> finishedUploads;
                std::vector<ViewRequest> viewRequests;
                std::vector<ImGuiViewTexture> viewTextures;
                FrameView frame;
                RateCounter rate;
                RenderTiming metrics;
                auto previousFrame = clock.now();
                targets.initialize(m_device);
                m_viewTargetsFailed = false;
                if (imguiHook != nullptr) {
                    imguiHook->start();
                    imguiStarted = true;
                }
                context.signalReady();

                while (!context.stopToken().stop_requested()) {
                    const bool requestedVsync = m_vsync.load(std::memory_order_relaxed);
                    if (requestedVsync != vsync) {
                        window.setVSync(requestedVsync);
                        vsync = requestedVsync;
                    }
                    const auto started = clock.now();
                    const std::uint64_t frameNumber = metrics.frame + 1;
                    {
                        TE_PROFILER_SCOPE("Render.PrepareFrame");
                        m_mailbox.deliverTo(history);
                        // After the packet, never before: simulation queues a handle's upload before it publishes
                        // the packet that names it, so taking uploads first can miss the ones this packet needs.
                        applyUploads(copies, frameNumber, uploadRecords, finishedUploads);
                        history.prepareFrame(started, input.presentationState(), frame);
                        copies.retireUnreachable(history.getPackets(), frameNumber);
                        copies.dropFinished(m_device.getCompletedFrame());
                    }
                    {
                        TE_PROFILER_SCOPE("Render.RenderFrame");
                        m_renderer.prepare(frame, copies);
                        const FramebufferSize size = window.framebufferSize();
                        const RenderExtent windowExtent{size.width, size.height};
                        const bool viewsDeclared = m_views.read(viewRequests);
                        if (viewsDeclared) {
                            drawViews(frame, copies, viewRequests, targets, windowExtent);
                        } else {
                            const PacketCamera* camera = frame.hasCamera ? &frame.camera : nullptr;
                            m_renderer.draw(frame, copies, ViewDraw{RenderTargetHandle{}, windowExtent, camera});
                        }
                        targets.collectImGuiTextures(viewTextures);
                    }
                    if (imguiStarted) {
                        imguiHook->draw(viewTextures);
                    }
                    m_device.signalFrame(frameNumber);

                    const auto submitted = clock.now();
                    {
                        TE_PROFILER_SCOPE("Render.PresentFrame");
                        window.swapBuffers();
                    }
                    TE_PROFILER_FRAME();
                    const auto completed = clock.now();
                    metrics.frame++;
                    metrics.frameInterval = std::chrono::duration<double>(completed - previousFrame).count();
                    metrics.renderWorkDuration = std::chrono::duration<double>(submitted - started).count();
                    metrics.sampledAt = completed;
                    rate.advance(metrics.frameInterval, 1);
                    metrics.framesPerSecond = rate.rate();
                    previousFrame = completed;
                    const std::lock_guard lock{m_timingMutex};
                    m_timing = metrics;
                }
            }
        } catch (...) {
            failure = std::current_exception();
        }
        if (contextClaimed) {
            if (imguiStarted) {
                imguiHook->stop();
            }
            targets.shutdown();
            copies.shutdown();
            m_renderer.shutdown();
            m_device.shutdown();
            window.releaseContext();
        }
        if (failure) {
            std::rethrow_exception(failure);
        }
    }

    void RenderThread::applyUploads(GpuCopies& copies, const std::uint64_t frame, std::vector<ResourceUploadRecord>& records, std::vector<FinishedUpload>& finished) {
        m_uploads.receive(records);
        if (records.empty()) {
            return;
        }
        finished.clear();
        copies.apply(records, frame, finished);
        m_uploads.reportFinished(finished);
    }

    void RenderThread::drawViews(const FrameView& frame, const GpuCopies& copies, const std::span<const ViewRequest> requests, ViewTargets& targets, const RenderExtent& windowExtent) {
        const std::error_code updateError = targets.update(requests);
        if (updateError && !m_viewTargetsFailed) {
            TE_LOGGER_ERROR("A view's render target could not be created, so that view is not drawn: {0}", updateError.message());
        }
        m_viewTargetsFailed = static_cast<bool>(updateError);

        m_renderer.draw(frame, copies, ViewDraw{RenderTargetHandle{}, windowExtent, nullptr});

        for (const ViewRequest& request: requests) {
            if (!request.visible) {
                continue;
            }
            const ViewTarget* target = targets.findTarget(request.token);
            if (target == nullptr) {
                continue;
            }
            const PacketCamera* mainCamera = frame.hasCamera ? &frame.camera : nullptr;
            const PacketCamera* camera = request.cameraSource == ViewCameraSource::Pose ? &request.pose : mainCamera;
            m_renderer.draw(frame, copies, ViewDraw{target->target, target->extent, camera, request.drawShapes, request.drawGrid, request.selection, request.viewMode});
        }
    }
}
