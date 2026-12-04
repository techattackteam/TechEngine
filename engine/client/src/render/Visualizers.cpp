#include <TechEngine/client/render/FramePacket.hpp>

#include <render/Visualizers.hpp>

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>

namespace TechEngine {
    static constexpr float SUN_ARROW_HEAD_LENGTH = 0.3f;
    static constexpr float SUN_ARROW_HEAD_WIDTH = 0.15f;
    static constexpr float MINIMUM_AXIS_LENGTH = 1e-6f;

    void Visualizers::build(const FramePacket& packet, const std::span<const Entity> selection) {
        m_vertices.clear();
        m_selection.assign(selection.begin(), selection.end());
        std::sort(m_selection.begin(), m_selection.end());

        for (const PacketSceneCamera& camera: packet.cameras) {
            addCameraFrustum(camera, isSelected(camera.entity) ? SELECTED_CAMERA_VISUALIZER_COLOR : CAMERA_VISUALIZER_COLOR);
        }
        for (const PacketLight<PointLight>& light: packet.pointLights) {
            addPointLight(light.world, light.light.range, isSelected(light.entity) ? SELECTED_LIGHT_VISUALIZER_COLOR : LIGHT_VISUALIZER_COLOR);
        }
        for (const PacketLight<SpotLight>& light: packet.spotLights) {
            const Vec4& color = isSelected(light.entity) ? SELECTED_LIGHT_VISUALIZER_COLOR : LIGHT_VISUALIZER_COLOR;
            addSpotLight(light.world, light.light.range, light.light.innerConeAngle, light.light.outerConeAngle, color);
        }
        for (const PacketLight<DirectionalLight>& light: packet.directionalLights) {
            addSun(light.world, isSelected(light.entity) ? SELECTED_LIGHT_VISUALIZER_COLOR : LIGHT_VISUALIZER_COLOR);
        }
    }

    void Visualizers::clear() {
        m_vertices.clear();
        m_selection.clear();
    }

    const std::vector<ShapeVertex>& Visualizers::getVertices() const {
        return m_vertices;
    }

    bool Visualizers::isSelected(const Entity entity) const {
        return std::binary_search(m_selection.begin(), m_selection.end(), entity);
    }

    void Visualizers::addCameraFrustum(const PacketSceneCamera& camera, const Vec4& color) {
        const Camera& settings = camera.camera.settings;
        const float slope = std::tan(glm::radians(settings.verticalFieldOfView) * 0.5f);
        std::array<Vec3, 8> corners{};
        const std::array<float, 2> distances{settings.nearPlane, settings.farPlane};
        for (std::size_t plane = 0; plane < distances.size(); plane++) {
            const float halfHeight = slope * distances[plane];
            const float halfWidth = halfHeight * CAMERA_VISUALIZER_ASPECT;
            const std::array<Vec3, 4> local{
                Vec3(-halfWidth, -halfHeight, -distances[plane]),
                Vec3(halfWidth, -halfHeight, -distances[plane]),
                Vec3(halfWidth, halfHeight, -distances[plane]),
                Vec3(-halfWidth, halfHeight, -distances[plane]),
            };
            for (std::size_t corner = 0; corner < local.size(); corner++) {
                corners[plane * 4 + corner] = Vec3(camera.camera.world * Vec4(local[corner], 1.0f));
            }
        }
        for (std::size_t corner = 0; corner < 4; corner++) {
            const std::size_t next = (corner + 1) % 4;
            addLine(corners[corner], corners[next], color);
            addLine(corners[4 + corner], corners[4 + next], color);
            addLine(corners[corner], corners[4 + corner], color);
        }
    }

    void Visualizers::addPointLight(const Mat4& world, const float range, const Vec4& color) {
        const Vec3 center = Vec3(world[3]);
        addCircle(center, Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), range, color);
        addCircle(center, Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), range, color);
        addCircle(center, Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), range, color);
    }

    void Visualizers::addSpotLight(const Mat4& world, const float range, const float innerConeAngle, const float outerConeAngle, const Vec4& color) {
        const Vec3 apex = Vec3(world[3]);
        const Vec3 right = getAxis(world, 0, Vec3(1.0f, 0.0f, 0.0f));
        const Vec3 up = getAxis(world, 1, Vec3(0.0f, 1.0f, 0.0f));
        const Vec3 forward = -getAxis(world, 2, Vec3(0.0f, 0.0f, 1.0f));

        const float outer = glm::radians(std::clamp(outerConeAngle, 0.0f, 90.0f));
        const Vec3 rimCenter = apex + forward * (range * std::cos(outer));
        const float rimRadius = range * std::sin(outer);
        addCircle(rimCenter, right, up, rimRadius, color);
        for (const Vec3& edge: {right, -right, up, -up}) {
            addLine(apex, rimCenter + edge * rimRadius, color);
        }

        const float inner = glm::radians(std::clamp(innerConeAngle, 0.0f, 90.0f));
        if (inner > 0.0f && inner < outer) {
            addCircle(apex + forward * (range * std::cos(inner)), right, up, range * std::sin(inner), color);
        }
    }

    void Visualizers::addSun(const Mat4& world, const Vec4& color) {
        const Vec3 origin = Vec3(world[3]);
        const Vec3 right = getAxis(world, 0, Vec3(1.0f, 0.0f, 0.0f));
        const Vec3 up = getAxis(world, 1, Vec3(0.0f, 1.0f, 0.0f));
        const Vec3 forward = -getAxis(world, 2, Vec3(0.0f, 0.0f, 1.0f));

        addCircle(origin, right, up, SUN_VISUALIZER_RADIUS, color);
        const Vec3 tip = origin + forward * SUN_VISUALIZER_LENGTH;
        addLine(origin, tip, color);
        const Vec3 headBase = tip - forward * SUN_ARROW_HEAD_LENGTH;
        for (const Vec3& side: {right, -right, up, -up}) {
            addLine(tip, headBase + side * SUN_ARROW_HEAD_WIDTH, color);
        }
    }

    void Visualizers::addCircle(const Vec3& center, const Vec3& axisA, const Vec3& axisB, const float radius, const Vec4& color) {
        const float step = glm::two_pi<float>() / static_cast<float>(VISUALIZER_CIRCLE_SEGMENTS);
        Vec3 previous = center + axisA * radius;
        for (std::size_t segment = 1; segment <= VISUALIZER_CIRCLE_SEGMENTS; segment++) {
            const float angle = step * static_cast<float>(segment);
            const Vec3 next = center + (axisA * std::cos(angle) + axisB * std::sin(angle)) * radius;
            addLine(previous, next, color);
            previous = next;
        }
    }

    void Visualizers::addLine(const Vec3& from, const Vec3& to, const Vec4& color) {
        m_vertices.push_back(ShapeVertex{from, color});
        m_vertices.push_back(ShapeVertex{to, color});
    }

    Vec3 Visualizers::getAxis(const Mat4& world, const int column, const Vec3& fallback) {
        const Vec3 axis = Vec3(world[column]);
        const float length = glm::length(axis);
        if (length < MINIMUM_AXIS_LENGTH) {
            return fallback;
        }
        return axis / length;
    }
}
