#include <TechEngine/base/diagnostics/Log.hpp>

#include <render/FramePacketPool.hpp>
#include <render/PacketHistory.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <utility>

namespace TechEngine {
    PacketHistory::PacketHistory(FramePacketPool& pool) : m_pool(&pool) {
    }

    PacketHistory::~PacketHistory() {
        m_pool->release(std::move(m_previous));
        m_pool->release(std::move(m_current));
    }

    void PacketHistory::acquire(std::unique_ptr<FramePacket> packet) {
        if (!std::isfinite(packet->fixedDeltaTime) || packet->fixedDeltaTime <= 0.0) {
            TE_LOGGER_ERROR("Rejected frame packet with invalid fixed interval");
            m_pool->release(std::move(packet));
            return;
        }
        if (!m_current || packet->timeline > m_current->timeline) {
            m_pool->release(std::move(m_previous));
            m_pool->release(std::move(m_current));
            m_current = std::move(packet);
            return;
        }
        if (packet->timeline == m_current->timeline && packet->tick == m_current->tick && packet->sequence > m_current->sequence) {
            m_pool->release(std::move(m_current));
            m_current = std::move(packet);
            return;
        }

        if (packet->timeline < m_current->timeline || packet->tick <= m_current->tick) {
            m_pool->release(std::move(packet));
            return;
        }
        if (packet->tickTime <= m_current->tickTime || packet->fixedDeltaTime != m_current->fixedDeltaTime) {
            TE_LOGGER_ERROR("Frame packet timeline changed without a new generation");
            m_pool->release(std::move(m_previous));
            m_pool->release(std::move(m_current));
        } else {
            m_pool->release(std::move(m_previous));
            m_previous = std::move(m_current);
        }
        m_current = std::move(packet);
    }

    double PacketHistory::alpha(Clock::TimePoint now) const {
        if (!m_previous || !m_current) {
            return 1.0;
        }
        const double gap = std::chrono::duration<double>(m_current->tickTime - m_previous->tickTime).count();
        const double elapsed = std::chrono::duration<double>(now - m_previous->tickTime).count() - m_current->fixedDeltaTime;
        return std::clamp(elapsed / gap, 0.0, 1.0);
    }

    void PacketHistory::prepareFrame(Clock::TimePoint now, const InputState& input, FrameView& out) const {
        const auto blend = static_cast<float>(alpha(now));
        out.packet = m_current.get();
        out.clearColor = m_current ? m_current->clearColor : std::array<float, 4>{};
        out.input = m_current ? m_current->input : InputState{};
        if (m_previous && m_current) {
            for (std::size_t i = 0; i < out.clearColor.size(); i++) {
                out.clearColor[i] = std::lerp(m_previous->clearColor[i], m_current->clearColor[i], blend);
            }
        }
        interpolateScene(blend, out);
        if (!m_current || input.focusGeneration > out.input.focusGeneration || (input.focusGeneration == out.input.focusGeneration && input.sequence >= out.input.sequence)) {
            out.input = input;
        }
    }

    std::array<const FramePacket*, 2> PacketHistory::getPackets() const {
        return {m_previous.get(), m_current.get()};
    }

    template<typename Record>
    void PacketHistory::interpolateWorlds(const std::vector<Record>* previous, const std::vector<Record>& current, const float blend, std::vector<Mat4>& out) {
        out.resize(current.size());
        for (std::size_t i = 0; i < current.size(); i++) {
            const Record& record = current[i];
            const Record* matched = nullptr;
            if (previous != nullptr) {
                if (i < previous->size() && (*previous)[i].entity == record.entity) {
                    matched = &(*previous)[i];
                } else {
                    const auto found = std::find_if(previous->begin(), previous->end(), [&](const Record& candidate) {
                        return candidate.entity == record.entity;
                    });
                    if (found != previous->end()) {
                        matched = &*found;
                    }
                }
            }
            out[i] = matched != nullptr ? blendWorld(matched->world, record.world, blend) : record.world;
        }
    }

    void PacketHistory::interpolateScene(float blend, FrameView& out) const {
        out.instanceWorlds.clear();
        out.directionalLightWorlds.clear();
        out.pointLightWorlds.clear();
        out.spotLightWorlds.clear();
        out.hasCamera = false;
        out.camera = PacketCamera{};

        if (!m_current) {
            return;
        }

        const auto& current = *m_current;
        interpolateWorlds(m_previous ? &m_previous->instances : nullptr, current.instances, blend, out.instanceWorlds);
        interpolateWorlds(m_previous ? &m_previous->directionalLights : nullptr, current.directionalLights, blend, out.directionalLightWorlds);
        interpolateWorlds(m_previous ? &m_previous->pointLights : nullptr, current.pointLights, blend, out.pointLightWorlds);
        interpolateWorlds(m_previous ? &m_previous->spotLights : nullptr, current.spotLights, blend, out.spotLightWorlds);

        if (current.hasMainCamera) {
            const PacketCamera& currentCamera = current.cameras[current.mainCamera].camera;
            out.hasCamera = true;
            if (m_previous && m_previous->hasMainCamera) {
                out.camera.world = blendWorld(m_previous->cameras[m_previous->mainCamera].camera.world, currentCamera.world, blend);
            } else {
                out.camera.world = currentCamera.world;
            }
            out.camera.settings = currentCamera.settings;
        }
    }

    Mat4 PacketHistory::blendWorld(const Mat4& from, const Mat4& to, float blend) {
        Mat4 world = Mat4(1.0f);
        for (int column = 0; column < 4; column++) {
            world[column] = glm::mix(from[column], to[column], blend);
        }
        return world;
    }
}
