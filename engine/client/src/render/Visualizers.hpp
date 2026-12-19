#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace TechEngine {
    struct FramePacket;
    struct PacketCameraPath;
    struct PacketSceneCamera;

    struct ShapeVertex {
        Vec3 position = Vec3(0.0f);
        // Linear RGB; the shape shader encodes it as the forward pass does. The alpha only shows on a triangle: lines are
        // drawn opaque.
        Vec4 color = Vec4(1.0f);
    };

    inline const Vec4 CAMERA_VISUALIZER_COLOR = Vec4(0.35f, 0.35f, 0.35f, 1.0f);
    inline const Vec4 SELECTED_CAMERA_VISUALIZER_COLOR = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    inline const Vec4 LIGHT_VISUALIZER_COLOR = Vec4(0.4f, 0.32f, 0.08f, 1.0f);
    inline const Vec4 SELECTED_LIGHT_VISUALIZER_COLOR = Vec4(1.0f, 0.85f, 0.25f, 1.0f);
    inline const Vec4 CAMERA_PATH_VISUALIZER_COLOR = Vec4(0.1f, 0.3f, 0.4f, 1.0f);
    inline const Vec4 SELECTED_CAMERA_PATH_VISUALIZER_COLOR = Vec4(0.35f, 0.85f, 1.0f, 1.0f);
    inline const Vec4 SELECTED_CAMERA_PATH_KEY_VISUALIZER_COLOR = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    inline const Vec4 CAMERA_PATH_KEY_POSITION_VISUALIZER_COLOR = Vec4(0.95f, 0.75f, 0.1f, 0.35f);
    inline const Vec4 CAMERA_PATH_PREVIEW_VISUALIZER_COLOR = Vec4(1.0f, 0.45f, 0.1f, 1.0f);

    // A camera carries no aspect ratio of its own, so its frustum is drawn at this one.
    inline constexpr float CAMERA_VISUALIZER_ASPECT = 16.0f / 9.0f;
    inline constexpr std::size_t VISUALIZER_CIRCLE_SEGMENTS = 32;
    inline constexpr float SUN_VISUALIZER_RADIUS = 0.5f;
    inline constexpr float SUN_VISUALIZER_LENGTH = 2.0f;

    class Visualizers {
    private:
        std::vector<ShapeVertex> m_vertices;
        std::vector<ShapeVertex> m_triangles;
        std::vector<Entity> m_selection;

    public:
        // The vertices are line pairs.
        void build(const FramePacket& packet, std::span<const Entity> selection);

        void clear();

        const std::vector<ShapeVertex>& getVertices() const;

        // Three vertices each, drawn see-through after the lines.
        const std::vector<ShapeVertex>& getTriangles() const;

    private:
        bool isSelected(Entity entity) const;

        void addCameraFrustum(const PacketSceneCamera& camera, const Vec4& color);

        void addCameraPath(const FramePacket& packet, const PacketCameraPath& path);

        void addCameraPathKey(const Mat4& world, const Vec4& color);

        void addDashedLine(const Vec3& from, const Vec3& to, const Vec4& color);

        void addPointLight(const Mat4& world, float range, const Vec4& color);

        void addSpotLight(const Mat4& world, float range, float innerConeAngle, float outerConeAngle, const Vec4& color);

        void addSun(const Mat4& world, const Vec4& color);

        void addCircle(const Vec3& center, const Vec3& axisA, const Vec3& axisB, float radius, const Vec4& color);

        void addLine(const Vec3& from, const Vec3& to, const Vec4& color);

        void addTriangle(const Vec3& a, const Vec3& b, const Vec3& c, const Vec4& color);

        static Vec3 getAxis(const Mat4& world, int column, const Vec3& fallback);
    };
}
