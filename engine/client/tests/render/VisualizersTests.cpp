#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/components/light/PointLight.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <render/Visualizers.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

using Catch::Approx;
using TechEngine::DirectionalLight;
using TechEngine::Entity;
using TechEngine::FramePacket;
using TechEngine::Mat4;
using TechEngine::PacketCameraPath;
using TechEngine::PacketCameraPathKey;
using TechEngine::PacketCameraPathPoint;
using TechEngine::PacketLight;
using TechEngine::PacketSceneCamera;
using TechEngine::PointLight;
using TechEngine::ShapeVertex;
using TechEngine::SpotLight;
using TechEngine::Vec3;
using TechEngine::Vec4;
using TechEngine::Visualizers;

static constexpr std::size_t CIRCLE_VERTICES = TechEngine::VISUALIZER_CIRCLE_SEGMENTS * 2;
static constexpr std::size_t FRUSTUM_VERTICES = 24;
static constexpr std::size_t CONE_VERTICES = CIRCLE_VERTICES + 8;
static constexpr std::size_t SUN_VERTICES = CIRCLE_VERTICES + 10;
static constexpr float TOLERANCE = 0.0001f;
static constexpr std::size_t KEY_CUBE_VERTICES = 36;

static PacketSceneCamera cameraAt(const Entity entity, const Mat4& world, const float verticalFieldOfView, const float nearPlane, const float farPlane) {
    PacketSceneCamera camera;
    camera.entity = entity;
    camera.camera.world = world;
    camera.camera.settings.verticalFieldOfView = verticalFieldOfView;
    camera.camera.settings.nearPlane = nearPlane;
    camera.camera.settings.farPlane = farPlane;
    return camera;
}

static PacketLight<PointLight> pointLightAt(const Entity entity, const Mat4& world, const float range) {
    PacketLight<PointLight> light;
    light.entity = entity;
    light.world = world;
    light.light.range = range;
    return light;
}

static PacketLight<SpotLight> spotLightAt(const Entity entity, const Mat4& world, const float range, const float innerConeAngle, const float outerConeAngle) {
    PacketLight<SpotLight> light;
    light.entity = entity;
    light.world = world;
    light.light.range = range;
    light.light.innerConeAngle = innerConeAngle;
    light.light.outerConeAngle = outerConeAngle;
    return light;
}

static bool isFinite(const ShapeVertex& vertex) {
    return std::isfinite(vertex.position.x) && std::isfinite(vertex.position.y) && std::isfinite(vertex.position.z);
}

static std::size_t countNear(const std::vector<ShapeVertex>& vertices, const Vec3& point) {
    return static_cast<std::size_t>(std::count_if(vertices.begin(), vertices.end(), [&](const ShapeVertex& vertex) {
        return glm::length(vertex.position - point) < TOLERANCE * 100.0f;
    }));
}

static std::size_t countColored(const std::vector<ShapeVertex>& vertices, const Vec4& color) {
    return static_cast<std::size_t>(std::count_if(vertices.begin(), vertices.end(), [&](const ShapeVertex& vertex) {
        return vertex.color == color;
    }));
}

TEST_CASE("visualizers of a packet with no camera and no light are empty, and a rebuild drops the previous lines", "[client][render][visualizers]") {
    Visualizers visualizers;
    FramePacket packet;
    visualizers.build(packet, {});
    CHECK(visualizers.getVertices().empty());

    packet.pointLights.push_back(pointLightAt(Entity{1, 0}, Mat4(1.0f), 5.0f));
    visualizers.build(packet, {});
    CHECK_FALSE(visualizers.getVertices().empty());

    packet.pointLights.clear();
    visualizers.build(packet, {});
    CHECK(visualizers.getVertices().empty());

    packet.pointLights.push_back(pointLightAt(Entity{1, 0}, Mat4(1.0f), 5.0f));
    visualizers.build(packet, {});
    visualizers.clear();
    CHECK(visualizers.getVertices().empty());
}

TEST_CASE("a camera's frustum joins its near and far rectangles with twelve lines, through its world matrix", "[client][render][visualizers]") {
    Visualizers visualizers;
    FramePacket packet;
    const Vec3 position{3.0f, 2.0f, -1.0f};
    packet.cameras.push_back(cameraAt(Entity{0, 0}, glm::translate(Mat4(1.0f), position), 90.0f, 1.0f, 10.0f));
    visualizers.build(packet, {});

    const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
    REQUIRE(vertices.size() == FRUSTUM_VERTICES);
    const float aspect = TechEngine::CAMERA_VISUALIZER_ASPECT;
    for (const float distance: {1.0f, 10.0f}) {
        for (const float x: {-1.0f, 1.0f}) {
            for (const float y: {-1.0f, 1.0f}) {
                const Vec3 corner = position + Vec3(x * distance * aspect, y * distance, -distance);
                INFO("corner " << corner.x << ", " << corner.y << ", " << corner.z);
                CHECK(countNear(vertices, corner) == 3);
            }
        }
    }
}

TEST_CASE("a camera whose far plane is before its near one draws the frustum it projects with", "[client][render][visualizers]") {
    Visualizers visualizers;
    FramePacket packet;
    packet.cameras.push_back(cameraAt(Entity{0, 0}, Mat4(1.0f), 90.0f, 10.0f, 1.0f));
    visualizers.build(packet, {});

    const TechEngine::ClipPlanes planes = packet.cameras[0].camera.settings.getClipPlanes();
    const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
    REQUIRE(vertices.size() == FRUSTUM_VERTICES);
    float nearest = -vertices[0].position.z;
    float farthest = nearest;
    for (const ShapeVertex& vertex: vertices) {
        nearest = std::min(nearest, -vertex.position.z);
        farthest = std::max(farthest, -vertex.position.z);
    }
    CHECK(nearest == Approx(10.0f));
    CHECK(farthest == Approx(planes.farPlane));
    CHECK(farthest > nearest);
}

TEST_CASE("a turned camera's frustum opens along its local -Z", "[client][render][visualizers]") {
    Visualizers visualizers;
    FramePacket packet;
    const Mat4 world = glm::rotate(Mat4(1.0f), glm::radians(90.0f), Vec3(0.0f, 1.0f, 0.0f));
    packet.cameras.push_back(cameraAt(Entity{0, 0}, world, 60.0f, 0.5f, 20.0f));
    visualizers.build(packet, {});

    const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
    REQUIRE(vertices.size() == FRUSTUM_VERTICES);
    const Vec3 forward = -Vec3(world[2]);
    float farthest = 0.0f;
    for (const ShapeVertex& vertex: vertices) {
        const float along = glm::dot(vertex.position, forward);
        CHECK(along >= 0.5f - TOLERANCE);
        farthest = std::max(farthest, along);
    }
    CHECK(farthest == Approx(20.0f));
}

TEST_CASE("a point light's reach is three circles of its range around its position, whatever its rotation and scale", "[client][render][visualizers]") {
    Visualizers visualizers;
    FramePacket packet;
    const Vec3 position{-2.0f, 4.0f, 7.0f};
    const Mat4 world = glm::scale(glm::rotate(glm::translate(Mat4(1.0f), position), glm::radians(30.0f), Vec3(1.0f, 1.0f, 0.0f)), Vec3(3.0f));
    packet.pointLights.push_back(pointLightAt(Entity{0, 0}, world, 6.0f));
    visualizers.build(packet, {});

    const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
    REQUIRE(vertices.size() == 3 * CIRCLE_VERTICES);
    for (const ShapeVertex& vertex: vertices) {
        CHECK(glm::length(vertex.position - position) == Approx(6.0f));
    }
}

TEST_CASE("a spot light's cone runs from its position along its local -Z and its edges end at its range", "[client][render][visualizers]") {
    Visualizers visualizers;
    FramePacket packet;
    const Vec3 position{1.0f, 5.0f, 0.0f};
    const Mat4 world = glm::rotate(glm::translate(Mat4(1.0f), position), glm::radians(-90.0f), Vec3(1.0f, 0.0f, 0.0f));
    packet.spotLights.push_back(spotLightAt(Entity{0, 0}, world, 8.0f, 0.0f, 30.0f));
    visualizers.build(packet, {});

    const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
    REQUIRE(vertices.size() == CONE_VERTICES);
    const Vec3 down{0.0f, -1.0f, 0.0f};
    const float rimDistance = 8.0f * std::cos(glm::radians(30.0f));
    for (const ShapeVertex& vertex: vertices) {
        const Vec3 offset = vertex.position - position;
        const float length = glm::length(offset);
        if (length < TOLERANCE) {
            continue;
        }
        CHECK(length == Approx(8.0f));
        CHECK(glm::dot(offset, down) == Approx(rimDistance));
    }
    CHECK(countNear(vertices, position) == 4);
}

TEST_CASE("a spot light draws the cone it lights: its inner circle inside the outer one, and its angles in range", "[client][render][visualizers]") {
    Visualizers visualizers;
    FramePacket packet;

    SECTION("an inner angle under the outer one adds its circle") {
        packet.spotLights.push_back(spotLightAt(Entity{0, 0}, Mat4(1.0f), 4.0f, 20.0f, 40.0f));
        visualizers.build(packet, {});
        CHECK(visualizers.getVertices().size() == CONE_VERTICES + CIRCLE_VERTICES);
    }

    SECTION("an inner angle equal to or over the outer one adds its circle just inside the outer one") {
        packet.spotLights.push_back(spotLightAt(Entity{0, 0}, Mat4(1.0f), 4.0f, 40.0f, 40.0f));
        packet.spotLights.push_back(spotLightAt(Entity{1, 0}, Mat4(1.0f), 4.0f, 60.0f, 40.0f));
        visualizers.build(packet, {});
        const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
        REQUIRE(vertices.size() == 2 * (CONE_VERTICES + CIRCLE_VERTICES));
        const float rimRadius = 4.0f * std::sin(glm::radians(40.0f));
        for (const ShapeVertex& vertex: vertices) {
            CHECK(glm::length(TechEngine::Vec2(vertex.position)) <= rimRadius + TOLERANCE);
        }
    }

    SECTION("an outer angle past 90 degrees opens to a flat disc of the range") {
        packet.spotLights.push_back(spotLightAt(Entity{0, 0}, Mat4(1.0f), 4.0f, 0.0f, 170.0f));
        visualizers.build(packet, {});
        const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
        REQUIRE(vertices.size() == CONE_VERTICES);
        for (const ShapeVertex& vertex: vertices) {
            CHECK(vertex.position.z == Approx(0.0f).margin(TOLERANCE));
            const float length = glm::length(vertex.position);
            CHECK((length < TOLERANCE || length == Approx(4.0f)));
        }
    }

    SECTION("an outer angle under the narrowest one is drawn at the narrowest one") {
        packet.spotLights.push_back(spotLightAt(Entity{0, 0}, Mat4(1.0f), 4.0f, -10.0f, -5.0f));
        visualizers.build(packet, {});
        const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
        REQUIRE(vertices.size() == CONE_VERTICES);
        const float rimRadius = 4.0f * std::sin(glm::radians(SpotLight::MIN_OUTER_CONE_ANGLE));
        for (const ShapeVertex& vertex: vertices) {
            const float radius = glm::length(TechEngine::Vec2(vertex.position));
            CHECK((radius < TOLERANCE || radius == Approx(rimRadius)));
        }
    }
}

TEST_CASE("a sun is a circle at its position and an arrow along its local -Z", "[client][render][visualizers]") {
    Visualizers visualizers;
    FramePacket packet;
    const Vec3 position{0.0f, 10.0f, 0.0f};
    PacketLight<DirectionalLight> sun;
    sun.world = glm::rotate(glm::translate(Mat4(1.0f), position), glm::radians(90.0f), Vec3(0.0f, 1.0f, 0.0f));
    packet.directionalLights.push_back(sun);
    visualizers.build(packet, {});

    const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
    REQUIRE(vertices.size() == SUN_VERTICES);
    const Vec3 tip = position + Vec3(-1.0f, 0.0f, 0.0f) * TechEngine::SUN_VISUALIZER_LENGTH;
    CHECK(countNear(vertices, tip) == 5);
    for (const ShapeVertex& vertex: vertices) {
        const Vec3 offset = vertex.position - position;
        CHECK(glm::length(offset) <= TechEngine::SUN_VISUALIZER_LENGTH + TOLERANCE);
    }
}

TEST_CASE("a light whose world matrix scales an axis to zero still draws finite lines", "[client][render][visualizers]") {
    Visualizers visualizers;
    FramePacket packet;
    const Mat4 flat = glm::scale(Mat4(1.0f), Vec3(0.0f));
    packet.spotLights.push_back(spotLightAt(Entity{0, 0}, flat, 4.0f, 10.0f, 30.0f));
    PacketLight<DirectionalLight> sun;
    sun.world = flat;
    packet.directionalLights.push_back(sun);
    visualizers.build(packet, {});

    const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
    REQUIRE(vertices.size() == CONE_VERTICES + CIRCLE_VERTICES + SUN_VERTICES);
    CHECK(std::all_of(vertices.begin(), vertices.end(), isFinite));
}

TEST_CASE("the selected cameras and lights are drawn in their brighter colour and the others are not", "[client][render][visualizers]") {
    Visualizers visualizers;
    FramePacket packet;
    const Entity camera{0, 0};
    const Entity otherCamera{1, 0};
    const Entity point{2, 0};
    const Entity spot{3, 0};
    const Entity sun{4, 0};
    const Entity otherPoint{5, 0};
    packet.cameras.push_back(cameraAt(camera, Mat4(1.0f), 60.0f, 0.1f, 5.0f));
    packet.cameras.push_back(cameraAt(otherCamera, Mat4(1.0f), 60.0f, 0.1f, 5.0f));
    packet.pointLights.push_back(pointLightAt(point, Mat4(1.0f), 2.0f));
    packet.pointLights.push_back(pointLightAt(otherPoint, Mat4(1.0f), 2.0f));
    packet.spotLights.push_back(spotLightAt(spot, Mat4(1.0f), 2.0f, 0.0f, 30.0f));
    PacketLight<DirectionalLight> directional;
    directional.entity = sun;
    packet.directionalLights.push_back(directional);

    SECTION("an unsorted selection holding entities with no visualizer and a stale generation") {
        const std::vector<Entity> selection{sun, Entity{40, 0}, point, Entity{camera.index, 7}, spot, camera};
        visualizers.build(packet, selection);
        const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
        CHECK(countColored(vertices, TechEngine::SELECTED_CAMERA_VISUALIZER_COLOR) == FRUSTUM_VERTICES);
        CHECK(countColored(vertices, TechEngine::CAMERA_VISUALIZER_COLOR) == FRUSTUM_VERTICES);
        CHECK(countColored(vertices, TechEngine::SELECTED_LIGHT_VISUALIZER_COLOR) == 3 * CIRCLE_VERTICES + CONE_VERTICES + SUN_VERTICES);
        CHECK(countColored(vertices, TechEngine::LIGHT_VISUALIZER_COLOR) == 3 * CIRCLE_VERTICES);
    }

    SECTION("a rebuild with no selection draws everything in the plain colour") {
        const std::vector<Entity> selection{camera, point, spot, sun, otherPoint, otherCamera};
        visualizers.build(packet, selection);
        visualizers.build(packet, {});
        const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
        CHECK(countColored(vertices, TechEngine::SELECTED_CAMERA_VISUALIZER_COLOR) == 0);
        CHECK(countColored(vertices, TechEngine::SELECTED_LIGHT_VISUALIZER_COLOR) == 0);
        CHECK(countColored(vertices, TechEngine::CAMERA_VISUALIZER_COLOR) == 2 * FRUSTUM_VERTICES);
        CHECK(countColored(vertices, TechEngine::LIGHT_VISUALIZER_COLOR) == 6 * CIRCLE_VERTICES + CONE_VERTICES + SUN_VERTICES);
    }
}

TEST_CASE("the selected colours are brighter than the plain ones in every channel", "[client][render][visualizers]") {
    for (int channel = 0; channel < 3; channel++) {
        CHECK(TechEngine::SELECTED_CAMERA_VISUALIZER_COLOR[channel] > TechEngine::CAMERA_VISUALIZER_COLOR[channel]);
        CHECK(TechEngine::SELECTED_LIGHT_VISUALIZER_COLOR[channel] > TechEngine::LIGHT_VISUALIZER_COLOR[channel]);
        CHECK(TechEngine::SELECTED_CAMERA_PATH_VISUALIZER_COLOR[channel] > TechEngine::CAMERA_PATH_VISUALIZER_COLOR[channel]);
    }
}

static void addPath(FramePacket& packet, const Entity entity, const std::vector<Vec3>& keys, const std::vector<PacketCameraPathPoint>& points, const std::vector<Entity>& keyEntities = {}) {
    PacketCameraPath path;
    path.entity = entity;
    path.firstKey = static_cast<std::uint32_t>(packet.cameraPathKeys.size());
    path.keyCount = static_cast<std::uint32_t>(keys.size());
    path.firstPoint = static_cast<std::uint32_t>(packet.cameraPathPoints.size());
    path.pointCount = static_cast<std::uint32_t>(points.size());
    for (std::size_t i = 0; i < keys.size(); i++) {
        PacketCameraPathKey key;
        key.entity = i < keyEntities.size() ? keyEntities[i] : Entity{static_cast<std::uint32_t>(100 + i), 0};
        key.world = glm::translate(Mat4(1.0f), keys[i]);
        packet.cameraPathKeys.push_back(key);
    }
    packet.cameraPathPoints.insert(packet.cameraPathPoints.end(), points.begin(), points.end());
    packet.cameraPaths.push_back(path);
}

static PacketCameraPathPoint pathPoint(const Vec3& position, const bool cut = false) {
    PacketCameraPathPoint point;
    point.position = position;
    point.cut = cut;
    return point;
}

static bool hasLine(const std::vector<ShapeVertex>& vertices, const Vec3& from, const Vec3& to) {
    for (std::size_t i = 0; i + 1 < vertices.size(); i += 2) {
        const bool forward = glm::length(vertices[i].position - from) < TOLERANCE && glm::length(vertices[i + 1].position - to) < TOLERANCE;
        const bool backward = glm::length(vertices[i].position - to) < TOLERANCE && glm::length(vertices[i + 1].position - from) < TOLERANCE;
        if (forward || backward) {
            return true;
        }
    }
    return false;
}

static std::size_t singleKeyMarkerVertices() {
    Visualizers visualizers;
    FramePacket packet;
    addPath(packet, Entity{0, 0}, {Vec3(0.0f)}, {});
    visualizers.build(packet, {});
    return visualizers.getVertices().size();
}

TEST_CASE("a camera path draws one solid line between each two of its points that are not a cut", "[client][render][visualizers][path]") {
    Visualizers visualizers;
    FramePacket packet;
    const std::vector<Vec3> line{Vec3(0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(2.0f, 1.0f, 0.0f), Vec3(3.0f, 1.0f, 2.0f), Vec3(4.0f, 0.0f, 2.0f)};
    std::vector<PacketCameraPathPoint> points;
    for (const Vec3& position: line) {
        points.push_back(pathPoint(position));
    }
    addPath(packet, Entity{0, 0}, {}, points);
    visualizers.build(packet, {});

    const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
    REQUIRE(vertices.size() == 2 * (line.size() - 1));
    for (std::size_t i = 0; i + 1 < line.size(); i++) {
        INFO("line " << i);
        CHECK(hasLine(vertices, line[i], line[i + 1]));
    }
    CHECK(countColored(vertices, TechEngine::CAMERA_PATH_VISUALIZER_COLOR) == vertices.size());
}

TEST_CASE("a camera path with no points and no keys draws nothing, and a path's first point never joins the previous path", "[client][render][visualizers][path]") {
    Visualizers visualizers;
    FramePacket packet;
    addPath(packet, Entity{0, 0}, {}, {});
    visualizers.build(packet, {});
    CHECK(visualizers.getVertices().empty());

    addPath(packet, Entity{1, 0}, {}, {pathPoint(Vec3(0.0f)), pathPoint(Vec3(1.0f, 0.0f, 0.0f))});
    addPath(packet, Entity{2, 0}, {}, {pathPoint(Vec3(5.0f, 0.0f, 0.0f)), pathPoint(Vec3(6.0f, 0.0f, 0.0f))});
    visualizers.build(packet, {});
    const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
    CHECK(vertices.size() == 4);
    CHECK_FALSE(hasLine(vertices, Vec3(1.0f, 0.0f, 0.0f), Vec3(5.0f, 0.0f, 0.0f)));
}

TEST_CASE("each key of a camera path adds the same small marker around its key", "[client][render][visualizers][path]") {
    const std::size_t marker = singleKeyMarkerVertices();
    REQUIRE(marker > 0);
    CHECK(marker % 2 == 0);

    Visualizers visualizers;
    FramePacket packet;
    const std::vector<Vec3> keys{Vec3(0.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3(20.0f, 5.0f, 0.0f)};
    addPath(packet, Entity{0, 0}, keys, {});
    visualizers.build(packet, {});

    const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
    REQUIRE(vertices.size() == keys.size() * marker);
    CHECK(std::all_of(vertices.begin(), vertices.end(), isFinite));
    for (const ShapeVertex& vertex: vertices) {
        const bool nearAKey = std::any_of(keys.begin(), keys.end(), [&](const Vec3& key) {
            return glm::length(vertex.position - key) <= 1.0f;
        });
        CHECK(nearAKey);
    }
}

TEST_CASE("a cut between two points is dashed: several dashes along the jump with gaps between them, and no solid line", "[client][render][visualizers][path]") {
    Visualizers visualizers;
    FramePacket packet;
    const Vec3 from{0.0f, 0.0f, 0.0f};
    const Vec3 to{10.0f, 0.0f, 0.0f};
    addPath(packet, Entity{0, 0}, {}, {pathPoint(from), pathPoint(to, true)});
    visualizers.build(packet, {});

    const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
    REQUIRE(vertices.size() >= 4);
    REQUIRE(vertices.size() % 2 == 0);
    CHECK_FALSE(hasLine(vertices, from, to));
    const float jump = glm::length(to - from);
    float drawn = 0.0f;
    for (std::size_t i = 0; i < vertices.size(); i += 2) {
        const Vec3 start = vertices[i].position;
        const Vec3 end = vertices[i + 1].position;
        for (const Vec3& point: {start, end}) {
            CHECK(point.x >= -TOLERANCE);
            CHECK(point.x <= jump + TOLERANCE);
            CHECK(point.y == Approx(0.0f).margin(TOLERANCE));
            CHECK(point.z == Approx(0.0f).margin(TOLERANCE));
        }
        const float dash = glm::length(end - start);
        CHECK(dash > 0.0f);
        CHECK(dash < jump);
        drawn += dash;
    }
    CHECK(drawn < jump);
}

TEST_CASE("a camera path is drawn brighter when it or one of its keys is selected, and a selected key's marker brighter still", "[client][render][visualizers][path]") {
    const std::size_t marker = singleKeyMarkerVertices();
    Visualizers visualizers;
    FramePacket packet;
    const Entity path{0, 0};
    const Entity firstKey{1, 0};
    const Entity secondKey{2, 0};
    addPath(packet, path, {Vec3(0.0f), Vec3(10.0f, 0.0f, 0.0f)}, {pathPoint(Vec3(0.0f)), pathPoint(Vec3(5.0f, 0.0f, 0.0f)), pathPoint(Vec3(10.0f, 0.0f, 0.0f))}, {firstKey, secondKey});
    const std::size_t lineVertices = 4;

    SECTION("nothing of the path selected") {
        const std::vector<Entity> selection{Entity{40, 0}};
        visualizers.build(packet, selection);
        const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
        CHECK(countColored(vertices, TechEngine::CAMERA_PATH_VISUALIZER_COLOR) == vertices.size());
    }

    SECTION("the path selected") {
        const std::vector<Entity> selection{path};
        visualizers.build(packet, selection);
        const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
        CHECK(countColored(vertices, TechEngine::SELECTED_CAMERA_PATH_VISUALIZER_COLOR) == vertices.size());
    }

    SECTION("one key selected") {
        const std::vector<Entity> selection{secondKey};
        visualizers.build(packet, selection);
        const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
        REQUIRE(vertices.size() == lineVertices + 2 * marker);
        CHECK(countColored(vertices, TechEngine::SELECTED_CAMERA_PATH_KEY_VISUALIZER_COLOR) == marker);
        CHECK(countColored(vertices, TechEngine::SELECTED_CAMERA_PATH_VISUALIZER_COLOR) == lineVertices + marker);
        for (const ShapeVertex& vertex: vertices) {
            if (vertex.color == TechEngine::SELECTED_CAMERA_PATH_KEY_VISUALIZER_COLOR) {
                CHECK(glm::length(vertex.position - Vec3(10.0f, 0.0f, 0.0f)) <= 1.0f);
            }
        }
    }

    const std::vector<ShapeVertex>& triangles = visualizers.getTriangles();
    CHECK(triangles.size() == 2 * KEY_CUBE_VERTICES);
    CHECK(countColored(triangles, TechEngine::CAMERA_PATH_KEY_POSITION_VISUALIZER_COLOR) == triangles.size());
}

TEST_CASE("a previewed camera's frustum is drawn in the preview colour, selected or not", "[client][render][visualizers][path]") {
    Visualizers visualizers;
    FramePacket packet;
    const Entity previewed{0, 0};
    const Entity other{1, 0};
    packet.cameras.push_back(cameraAt(previewed, Mat4(1.0f), 60.0f, 0.1f, 5.0f));
    packet.cameras.back().previewed = true;
    packet.cameras.push_back(cameraAt(other, Mat4(1.0f), 60.0f, 0.1f, 5.0f));

    SECTION("not selected") {
        visualizers.build(packet, {});
    }

    SECTION("selected") {
        const std::vector<Entity> selection{previewed};
        visualizers.build(packet, selection);
    }

    const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
    REQUIRE(vertices.size() == 2 * FRUSTUM_VERTICES);
    CHECK(countColored(vertices, TechEngine::CAMERA_PATH_PREVIEW_VISUALIZER_COLOR) == FRUSTUM_VERTICES);
    CHECK(countColored(vertices, TechEngine::CAMERA_VISUALIZER_COLOR) == FRUSTUM_VERTICES);
}

TEST_CASE("each key draws a small see-through cube as triangles, centred on its key and turned with it", "[client][render][visualizers][path]") {
    Visualizers visualizers;
    FramePacket packet;
    const Vec3 position{4.0f, 2.0f, -3.0f};
    PacketCameraPathKey key;
    key.entity = Entity{7, 0};
    key.world = glm::scale(glm::rotate(glm::translate(Mat4(1.0f), position), glm::radians(90.0f), Vec3(0.0f, 1.0f, 0.0f)), Vec3(5.0f));
    packet.cameraPathKeys.push_back(key);
    PacketCameraPath path;
    path.keyCount = 1;
    packet.cameraPaths.push_back(path);
    visualizers.build(packet, {});

    CHECK(countColored(visualizers.getVertices(), TechEngine::CAMERA_PATH_KEY_POSITION_VISUALIZER_COLOR) == 0);
    const std::vector<ShapeVertex>& triangles = visualizers.getTriangles();
    REQUIRE(triangles.size() == KEY_CUBE_VERTICES);
    CHECK(countColored(triangles, TechEngine::CAMERA_PATH_KEY_POSITION_VISUALIZER_COLOR) == KEY_CUBE_VERTICES);
    CHECK(TechEngine::CAMERA_PATH_KEY_POSITION_VISUALIZER_COLOR.a > 0.0f);
    CHECK(TechEngine::CAMERA_PATH_KEY_POSITION_VISUALIZER_COLOR.a < 1.0f);

    Vec3 center{0.0f};
    for (const ShapeVertex& vertex: triangles) {
        center += vertex.position / static_cast<float>(triangles.size());
    }
    CHECK(glm::length(center - position) < TOLERANCE * 100.0f);
    const float half = std::abs(triangles[0].position.x - position.x);
    CHECK(half > 0.0f);
    CHECK(half < 0.5f);
    for (const ShapeVertex& vertex: triangles) {
        const Vec3 local = vertex.position - position;
        CHECK(std::abs(local.x) == Approx(half));
        CHECK(std::abs(local.y) == Approx(half));
        CHECK(std::abs(local.z) == Approx(half));
    }
    float area = 0.0f;
    for (std::size_t i = 0; i < triangles.size(); i += 3) {
        area += 0.5f * glm::length(glm::cross(triangles[i + 1].position - triangles[i].position, triangles[i + 2].position - triangles[i].position));
    }
    CHECK(area == Approx(6.0f * 4.0f * half * half));
}

TEST_CASE("a rebuild and a clear drop the previous triangles", "[client][render][visualizers][path]") {
    Visualizers visualizers;
    FramePacket packet;
    addPath(packet, Entity{0, 0}, {Vec3(0.0f)}, {});
    visualizers.build(packet, {});
    CHECK_FALSE(visualizers.getTriangles().empty());

    visualizers.build(FramePacket{}, {});
    CHECK(visualizers.getTriangles().empty());

    visualizers.build(packet, {});
    visualizers.clear();
    CHECK(visualizers.getTriangles().empty());
}
