#pragma once

#include <TechEngine/client/render/ImGuiHook.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace TechEngineTests {
    struct ImGuiHookCall {
        std::string name;
        std::thread::id thread;
        bool contextCurrent = false;
        int drawFramebuffer = -1;
        std::vector<TechEngine::ImGuiViewTexture> viewTextures;
    };

    // Runs on the render thread inside each call, so a GL case can read the context there.
    using ImGuiHookProbe = std::function<void(ImGuiHookCall&)>;

    class RecordingImGuiHook final : public TechEngine::ImGuiHook {
    private:
        mutable std::mutex m_mutex;
        std::condition_variable m_changed;
        std::vector<ImGuiHookCall> m_calls;
        bool m_throwOnDraw = false;
        ImGuiHookProbe m_probe;

    public:
        explicit RecordingImGuiHook(const bool throwOnDraw = false, ImGuiHookProbe probe = {}) : m_throwOnDraw(throwOnDraw), m_probe(std::move(probe)) {
        }

        void start() override {
            record(ImGuiHookCall{.name = "start"});
        }

        void draw(const std::span<const TechEngine::ImGuiViewTexture> viewTextures) override {
            record(ImGuiHookCall{.name = "draw", .viewTextures = {viewTextures.begin(), viewTextures.end()}});
            if (m_throwOnDraw) {
                throw std::runtime_error{"ImGui hook draw failed"};
            }
        }

        void stop() override {
            record(ImGuiHookCall{.name = "stop"});
        }

        bool waitForDraws(const std::size_t count) const {
            std::unique_lock lock{m_mutex};
            return const_cast<std::condition_variable&>(m_changed).wait_for(lock, std::chrono::seconds{5}, [&] {
                return drawCount() >= count;
            });
        }

        std::vector<ImGuiHookCall> calls() const {
            const std::lock_guard lock{m_mutex};
            return m_calls;
        }

    private:
        void record(ImGuiHookCall call) {
            call.thread = std::this_thread::get_id();
            if (m_probe) {
                m_probe(call);
            }
            {
                const std::lock_guard lock{m_mutex};
                m_calls.push_back(std::move(call));
            }
            m_changed.notify_all();
        }

        std::size_t drawCount() const {
            std::size_t count = 0;
            for (const ImGuiHookCall& call: m_calls) {
                if (call.name == "draw") {
                    count++;
                }
            }
            return count;
        }
    };
}
