#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/components/Transform.hpp>

#include <render/FramePacketPool.hpp>
#include <render/PacketHistory.hpp>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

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
            m_isMatchStale = true;
            return;
        }
        if (packet->timeline == m_current->timeline && packet->tick == m_current->tick && packet->sequence > m_current->sequence) {
            m_pool->release(std::move(m_current));
            m_current = std::move(packet);
            m_isMatchStale = true;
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
        m_isMatchStale = true;
    }

    double PacketHistory::alpha(Clock::TimePoint now) const {
        if (!m_previous || !m_current) {
            return 1.0;
        }
        const double gap = std::chrono::duration<double>(m_current->tickTime - m_previous->tickTime).count();
        const double elapsed = std::chrono::duration<double>(now - m_previous->tickTime).count() - m_current->fixedDeltaTime;
        return std::clamp(elapsed / gap, 0.0, 1.0);
    }

    void PacketHistory::prepareFrame(Clock::TimePoint now, const InputState& input, FrameView& out) {
        if (m_isMatchStale) {
            matchInstances();
            m_isMatchStale = false;
        }
        const auto blend = static_cast<float>(alpha(now));
        out.packet = m_current.get();
        out.previousPacket = m_previous.get();
        out.previousInstances = m_previousInstances;
        out.blend = blend;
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

    void PacketHistory::matchInstances() {
        m_previousInstances.clear();
        if (!m_current) {
            return;
        }

        m_previousInstances.resize(m_current->instances.size(), NO_PREVIOUS_INSTANCE);
        if (!m_previous) {
            return;
        }

        const std::vector<PacketInstance>& previous = m_previous->instances;
        const std::vector<PacketInstance>& current = m_current->instances;
        bool isLookupBuilt = false;
        for (std::size_t i = 0; i < current.size(); i++) {
            const Entity entity = current[i].entity;
            if (i < previous.size() && previous[i].entity == entity) {
                m_previousInstances[i] = static_cast<std::uint32_t>(i);
                continue;
            }

            if (!isLookupBuilt) {
                for (std::size_t p = 0; p < previous.size(); p++) {
                    const std::size_t index = previous[p].entity.index;
                    if (index >= m_previousPositions.size()) {
                        m_previousPositions.resize(index + 1);
                    }
                    m_previousPositions[index] = static_cast<std::uint32_t>(p);
                }
                isLookupBuilt = true;
            }

            if (entity.index >= m_previousPositions.size()) {
                continue;
            }

            const std::uint32_t position = m_previousPositions[entity.index];
            if (position < previous.size() && previous[position].entity == entity) {
                m_previousInstances[i] = position;
            }
        }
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
        out.directionalLightWorlds.clear();
        out.pointLightWorlds.clear();
        out.spotLightWorlds.clear();
        out.hasCamera = false;
        out.camera = PacketCamera{};

        if (!m_current) {
            return;
        }

        const auto& current = *m_current;
        interpolateWorlds(m_previous ? &m_previous->directionalLights : nullptr, current.directionalLights, blend, out.directionalLightWorlds);
        interpolateWorlds(m_previous ? &m_previous->pointLights : nullptr, current.pointLights, blend, out.pointLightWorlds);
        interpolateWorlds(m_previous ? &m_previous->spotLights : nullptr, current.spotLights, blend, out.spotLightWorlds);

        if (current.hasMainCamera) {
            const PacketSceneCamera& currentCamera = current.cameras[current.mainCamera];
            out.hasCamera = true;
            out.camera = currentCamera.camera;
            if (m_previous && m_previous->hasMainCamera) {
                const PacketSceneCamera& previousCamera = m_previous->cameras[m_previous->mainCamera];
                if (continuesCamera(previousCamera, currentCamera)) {
                    out.camera = blendCamera(previousCamera.camera, currentCamera.camera, blend);
                }
            }
        }
    }

    bool PacketHistory::continuesCamera(const PacketSceneCamera& previous, const PacketSceneCamera& current) {
        if (previous.entity != current.entity) {
            return false;
        }
        if (previous.camera.settings.cutCount != current.camera.settings.cutCount) {
            return false;
        }
        return true;
    }

    PacketCamera PacketHistory::blendCamera(const PacketCamera& from, const PacketCamera& to, const float blend) {
        const TransformValues fromValues = decomposeWorld(from.world);
        const TransformValues toValues = decomposeWorld(to.world);
        const Vec3 position = glm::mix(fromValues.position, toValues.position, blend);
        const Vec3 scale = glm::mix(fromValues.scale, toValues.scale, blend);
        const Mat3 basis = glm::mat3_cast(glm::slerp(fromValues.rotation, toValues.rotation, blend));

        PacketCamera camera = to;
        for (int column = 0; column < 3; column++) {
            camera.world[column] = Vec4(basis[column] * scale[column], 0.0f);
        }
        camera.world[3] = Vec4(position, 1.0f);
        camera.settings.verticalFieldOfView = std::lerp(from.settings.verticalFieldOfView, to.settings.verticalFieldOfView, blend);
        camera.settings.exposure = std::lerp(from.settings.exposure, to.settings.exposure, blend);
        return camera;
    }

    TransformValues PacketHistory::decomposeWorld(const Mat4& world) {
        TransformValues values;
        Mat3 basis = Mat3(1.0f);
        for (int column = 0; column < 3; column++) {
            const Vec3 axis = Vec3(world[column]);
            values.scale[column] = glm::length(axis);
            // quat_cast reads a scaled basis as a different rotation, so each axis goes back to unit length first.
            basis[column] = axis / values.scale[column];
        }
        values.position = Vec3(world[3]);
        values.rotation = glm::quat_cast(basis);
        return values;
    }

    Mat4 PacketHistory::blendWorld(const Mat4& from, const Mat4& to, float blend) {
        Mat4 world = Mat4(1.0f);
        for (int column = 0; column < 4; column++) {
            world[column] = glm::mix(from[column], to[column], blend);
        }
        return world;
    }
}
