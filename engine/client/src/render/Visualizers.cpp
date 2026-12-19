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
    static constexpr float CAMERA_PATH_KEY_MARKER_LENGTH = 0.4f;
    static constexpr float CAMERA_PATH_KEY_MARKER_HALF_HEIGHT = 0.15f;
    static constexpr float CAMERA_PATH_KEY_MARKER_UP_HEIGHT = 0.1f;
    static constexpr float CAMERA_PATH_KEY_CUBE_HALF_SIZE = 0.04f;
    static constexpr float CAMERA_PATH_DASH_LENGTH = 0.25f;
    static constexpr std::size_t CAMERA_PATH_MIN_DASHES = 2;

    void Visualizers::build(const FramePacket& packet, const std::span<const Entity> selection) {
        m_vertices.clear();
        m_triangles.clear();
        m_selection.assign(selection.begin(), selection.end());
        std::sort(m_selection.begin(), m_selection.end());

        for (const PacketSceneCamera& camera: packet.cameras) {
            const Vec4& selectedColor = isSelected(camera.entity) ? SELECTED_CAMERA_VISUALIZER_COLOR : CAMERA_VISUALIZER_COLOR;
            addCameraFrustum(camera, camera.previewed ? CAMERA_PATH_PREVIEW_VISUALIZER_COLOR : selectedColor);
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
        for (const PacketCameraPath& path: packet.cameraPaths) {
            addCameraPath(packet, path);
        }
    }

    void Visualizers::clear() {
        m_vertices.clear();
        m_triangles.clear();
        m_selection.clear();
    }

    const std::vector<ShapeVertex>& Visualizers::getVertices() const {
        return m_vertices;
    }

    const std::vector<ShapeVertex>& Visualizers::getTriangles() const {
        return m_triangles;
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

    void Visualizers::addCameraPath(const FramePacket& packet, const PacketCameraPath& path) {
        const std::span<const PacketCameraPathKey> keys(packet.cameraPathKeys.data() + path.firstKey, path.keyCount);
        const std::span<const PacketCameraPathPoint> points(packet.cameraPathPoints.data() + path.firstPoint, path.pointCount);

        const bool keySelected = std::any_of(keys.begin(), keys.end(), [this](const PacketCameraPathKey& key) {
            return isSelected(key.entity);
        });
        const Vec4& color = isSelected(path.entity) || keySelected ? SELECTED_CAMERA_PATH_VISUALIZER_COLOR : CAMERA_PATH_VISUALIZER_COLOR;

        for (std::size_t i = 1; i < points.size(); i++) {
            if (points[i].cut) {
                addDashedLine(points[i - 1].position, points[i].position, color);
            } else {
                addLine(points[i - 1].position, points[i].position, color);
            }
        }
        for (const PacketCameraPathKey& key: keys) {
            addCameraPathKey(key.world, isSelected(key.entity) ? SELECTED_CAMERA_PATH_KEY_VISUALIZER_COLOR : color);
        }
    }

    void Visualizers::addCameraPathKey(const Mat4& world, const Vec4& color) {
        const Vec3 apex = Vec3(world[3]);
        const Vec3 right = getAxis(world, 0, Vec3(1.0f, 0.0f, 0.0f));
        const Vec3 up = getAxis(world, 1, Vec3(0.0f, 1.0f, 0.0f));
        const Vec3 forward = -getAxis(world, 2, Vec3(0.0f, 0.0f, 1.0f));

        const float halfHeight = CAMERA_PATH_KEY_MARKER_HALF_HEIGHT;
        const float halfWidth = halfHeight * CAMERA_VISUALIZER_ASPECT;
        const Vec3 center = apex + forward * CAMERA_PATH_KEY_MARKER_LENGTH;
        const std::array<Vec3, 4> frustumCorners{
            center - right * halfWidth - up * halfHeight,
            center + right * halfWidth - up * halfHeight,
            center + right * halfWidth + up * halfHeight,
            center - right * halfWidth + up * halfHeight,
        };
        for (std::size_t corner = 0; corner < frustumCorners.size(); corner++) {
            addLine(apex, frustumCorners[corner], color);
            addLine(frustumCorners[corner], frustumCorners[(corner + 1) % frustumCorners.size()], color);
        }

        const Vec3 topCenter = center + up * halfHeight;
        const Vec3 upLeft = topCenter - right * CAMERA_PATH_KEY_MARKER_UP_HEIGHT;
        const Vec3 upRight = topCenter + right * CAMERA_PATH_KEY_MARKER_UP_HEIGHT;
        const Vec3 upTip = topCenter + up * CAMERA_PATH_KEY_MARKER_UP_HEIGHT;
        addLine(upLeft, upTip, color);
        addLine(upTip, upRight, color);
        addLine(upRight, upLeft, color);

        const float half = CAMERA_PATH_KEY_CUBE_HALF_SIZE;
        const Vec3 x = right * half;
        const Vec3 y = up * half;
        const Vec3 z = forward * half;
        // Corner i sits at +x when bit 0 is set, +y for bit 1 and +z for bit 2.
        std::array<Vec3, 8> cubeCorners{};
        for (std::size_t corner = 0; corner < cubeCorners.size(); corner++) {
            cubeCorners[corner] = apex + ((corner & 1) != 0 ? x : -x) + ((corner & 2) != 0 ? y : -y) + ((corner & 4) != 0 ? z : -z);
        }
        const std::array<std::array<std::size_t, 4>, 6> faces{{
            {0, 2, 6, 4},
            {1, 5, 7, 3},
            {0, 4, 5, 1},
            {2, 3, 7, 6},
            {0, 1, 3, 2},
            {4, 6, 7, 5},
        }};
        for (const std::array<std::size_t, 4>& face: faces) {
            addTriangle(cubeCorners[face[0]], cubeCorners[face[1]], cubeCorners[face[2]], CAMERA_PATH_KEY_POSITION_VISUALIZER_COLOR);
            addTriangle(cubeCorners[face[0]], cubeCorners[face[2]], cubeCorners[face[3]], CAMERA_PATH_KEY_POSITION_VISUALIZER_COLOR);
        }
    }

    void Visualizers::addDashedLine(const Vec3& from, const Vec3& to, const Vec4& color) {
        const Vec3 offset = to - from;
        const float length = glm::length(offset);
        if (length < MINIMUM_AXIS_LENGTH) {
            return;
        }
        const Vec3 direction = offset / length;
        const auto fitting = static_cast<std::size_t>(length / (2.0f * CAMERA_PATH_DASH_LENGTH));
        const std::size_t dashes = std::max(CAMERA_PATH_MIN_DASHES, fitting);
        const float step = length / static_cast<float>(dashes);
        for (std::size_t dash = 0; dash < dashes; dash++) {
            const float start = step * static_cast<float>(dash);
            addLine(from + direction * start, from + direction * (start + step * 0.5f), color);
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

    void Visualizers::addTriangle(const Vec3& a, const Vec3& b, const Vec3& c, const Vec4& color) {
        m_triangles.push_back(ShapeVertex{a, color});
        m_triangles.push_back(ShapeVertex{b, color});
        m_triangles.push_back(ShapeVertex{c, color});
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
