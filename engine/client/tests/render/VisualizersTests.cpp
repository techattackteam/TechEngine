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
#include <vector>

using Catch::Approx;
using TechEngine::DirectionalLight;
using TechEngine::Entity;
using TechEngine::FramePacket;
using TechEngine::Mat4;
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

TEST_CASE("a spot light draws its inner cone only when it is narrower than the outer one, and clamps its angles to 90 degrees", "[client][render][visualizers]") {
    Visualizers visualizers;
    FramePacket packet;

    SECTION("an inner angle under the outer one adds its circle") {
        packet.spotLights.push_back(spotLightAt(Entity{0, 0}, Mat4(1.0f), 4.0f, 20.0f, 40.0f));
        visualizers.build(packet, {});
        CHECK(visualizers.getVertices().size() == CONE_VERTICES + CIRCLE_VERTICES);
    }

    SECTION("an inner angle equal to or over the outer one adds nothing") {
        packet.spotLights.push_back(spotLightAt(Entity{0, 0}, Mat4(1.0f), 4.0f, 40.0f, 40.0f));
        packet.spotLights.push_back(spotLightAt(Entity{1, 0}, Mat4(1.0f), 4.0f, 60.0f, 40.0f));
        visualizers.build(packet, {});
        CHECK(visualizers.getVertices().size() == 2 * CONE_VERTICES);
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

    SECTION("a negative outer angle closes to a line along the axis") {
        packet.spotLights.push_back(spotLightAt(Entity{0, 0}, Mat4(1.0f), 4.0f, -10.0f, -5.0f));
        visualizers.build(packet, {});
        const std::vector<ShapeVertex>& vertices = visualizers.getVertices();
        REQUIRE(vertices.size() == CONE_VERTICES);
        for (const ShapeVertex& vertex: vertices) {
            CHECK(vertex.position.x == Approx(0.0f).margin(TOLERANCE));
            CHECK(vertex.position.y == Approx(0.0f).margin(TOLERANCE));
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
    }
}
