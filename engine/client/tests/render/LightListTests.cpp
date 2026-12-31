#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/core/components/light/PointLight.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <render/FrameView.hpp>
#include <render/LightList.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

using TechEngine::Entity;
using TechEngine::FramePacket;
using TechEngine::FrameView;
using TechEngine::GpuLight;
using TechEngine::LightBounds;
using TechEngine::LightList;
using TechEngine::Mat4;
using TechEngine::SpotCone;
using TechEngine::SpotLight;
using TechEngine::Vec3;

static constexpr double PI = std::numbers::pi;

static double cosineOfDegrees(const double degrees) {
    return std::cos(degrees * PI / 180.0);
}

static void addPointLight(FramePacket& packet, FrameView& view, const Mat4& world, const float luminousPower, const float range) {
    TechEngine::PacketLight<TechEngine::PointLight> point;
    point.entity = Entity{static_cast<std::uint32_t>(packet.pointLights.size() + 1), 0};
    point.world = world;
    point.light.luminousPower = luminousPower;
    point.light.range = range;
    packet.pointLights.push_back(point);
    view.pointLightWorlds.push_back(world);
}

static void addSpotLight(FramePacket& packet, FrameView& view, const Mat4& world, const float innerConeAngle, const float outerConeAngle) {
    TechEngine::PacketLight<TechEngine::SpotLight> spot;
    spot.entity = Entity{static_cast<std::uint32_t>(100 + packet.spotLights.size()), 0};
    spot.world = world;
    spot.light.innerConeAngle = innerConeAngle;
    spot.light.outerConeAngle = outerConeAngle;
    packet.spotLights.push_back(spot);
    view.spotLightWorlds.push_back(world);
}

static GpuLight buildSpotLight(const float innerConeAngle, const float outerConeAngle) {
    FramePacket packet;
    FrameView view;
    view.packet = &packet;
    addSpotLight(packet, view, Mat4(1.0f), innerConeAngle, outerConeAngle);
    LightList list;
    list.build(view);
    REQUIRE(list.getLights().size() == 1);
    return list.getLights()[0];
}

// The cone term of lightLocal in Forward.frag.glsl, in floats as the shader computes it.
static float coneAttenuationAt(const GpuLight& light, const float degreesFromAxis) {
    const float cosine = std::cos(glm::radians(degreesFromAxis));
    const float cone = std::clamp(cosine * light.coneScale + light.coneOffset, 0.0f, 1.0f);
    return cone * cone;
}

static float lengthOf(const Vec3& vector) {
    return glm::length(vector);
}

TEST_CASE("a point light's intensity is its lumens over 4 pi, and no lumens give no light", "[client][lights]") {
    CHECK(LightList::getPointIntensity(800.0f) == Catch::Approx(800.0 / (4.0 * PI)));
    CHECK(LightList::getPointIntensity(4.0f * std::numbers::pi_v<float>) == Catch::Approx(1.0));
    CHECK(LightList::getPointIntensity(0.0f) == 0.0f);
}

TEST_CASE("a spot light's intensity is its lumens over its cone's solid angle, so a narrower cone is brighter", "[client][lights]") {
    CHECK(LightList::getSpotIntensity(800.0f, SpotCone{0.0f, 90.0f}) == Catch::Approx(800.0 / (2.0 * PI)));
    CHECK(LightList::getSpotIntensity(800.0f, SpotCone{0.0f, 60.0f}) == Catch::Approx(800.0 / PI));
    CHECK(LightList::getSpotIntensity(800.0f, SpotCone{0.0f, 45.0f}) == Catch::Approx(800.0 / (2.0 * PI * (1.0 - cosineOfDegrees(45.0)))));
    // 32-bit rounding in 1 - cos alone is up to 0.03% off at these angles.
    CHECK(LightList::getSpotIntensity(800.0f, SpotCone{0.0f, 1.0f}) == Catch::Approx(800.0 / (2.0 * PI * (1.0 - cosineOfDegrees(1.0)))).epsilon(0.001));
    CHECK(LightList::getSpotIntensity(800.0f, SpotCone{0.0f, 0.5f}) == Catch::Approx(800.0 / (2.0 * PI * (1.0 - cosineOfDegrees(0.5)))).epsilon(0.001));
    CHECK(LightList::getSpotIntensity(800.0f, SpotCone{0.0f, 20.0f}) > LightList::getSpotIntensity(800.0f, SpotCone{0.0f, 45.0f}));
    CHECK(LightList::getSpotIntensity(800.0f, SpotCone{30.0f, 45.0f}) == LightList::getSpotIntensity(800.0f, SpotCone{0.0f, 45.0f}));
    CHECK(LightList::getSpotIntensity(0.0f, SpotCone{0.0f, 45.0f}) == 0.0f);
}

TEST_CASE("the cone's scale and offset make its term 1 at the inner angle and 0 at the outer", "[client][lights]") {
    const SpotCone cone{20.0f, 45.0f};
    const float scale = LightList::getConeScale(cone);
    const float offset = LightList::getConeOffset(cone, scale);
    CHECK(scale == Catch::Approx(1.0 / (cosineOfDegrees(20.0) - cosineOfDegrees(45.0))));
    CHECK(offset == Catch::Approx(-cosineOfDegrees(45.0) * scale));
    CHECK(cosineOfDegrees(20.0) * scale + offset == Catch::Approx(1.0));
    CHECK(cosineOfDegrees(45.0) * scale + offset == Catch::Approx(0.0).margin(1e-5));
    CHECK(cosineOfDegrees(32.5) * scale + offset > 0.0);
    CHECK(cosineOfDegrees(32.5) * scale + offset < 1.0);
}

TEST_CASE("a spot light with a zero or tiny outer angle is the same light as one at the narrowest angle, and is finite", "[client][lights][cone]") {
    const GpuLight narrowest = buildSpotLight(0.0f, SpotLight::MIN_OUTER_CONE_ANGLE);
    REQUIRE(std::isfinite(narrowest.intensity.x));
    REQUIRE(narrowest.intensity.x > 0.0f);
    for (const float outer: {0.0f, 0.25f, -5.0f}) {
        INFO("outer " << outer);
        const GpuLight light = buildSpotLight(0.0f, outer);
        CHECK(light.intensity.x == narrowest.intensity.x);
        CHECK(light.coneScale == narrowest.coneScale);
        CHECK(light.coneOffset == narrowest.coneOffset);
    }
}

TEST_CASE("every spot light is full on its axis and dark at its outer angle, however narrow its cone", "[client][lights][cone]") {
    struct Case {
        float inner;
        float outer;
        float litOuter;
    };
    const std::vector<Case> cases{
        {0.0f, 0.0f, 0.5f},
        {0.0f, 0.5f, 0.5f},
        {0.5f, 0.5f, 0.5f},
        {0.0f, 1.0f, 1.0f},
        {1.0f, 1.0f, 1.0f},
        {0.0f, 2.5f, 2.5f},
        {0.0f, 45.0f, 45.0f},
        {20.0f, 45.0f, 45.0f},
        {45.0f, 45.0f, 45.0f},
        {60.0f, 45.0f, 45.0f},
        {90.0f, 90.0f, 90.0f},
    };
    for (const Case& angles: cases) {
        INFO("inner " << angles.inner << ", outer " << angles.outer);
        const GpuLight light = buildSpotLight(angles.inner, angles.outer);
        CHECK(coneAttenuationAt(light, 0.0f) == Catch::Approx(1.0f).margin(0.01));
        CHECK(coneAttenuationAt(light, angles.litOuter) == Catch::Approx(0.0f).margin(0.001));
        CHECK(coneAttenuationAt(light, angles.litOuter * 1.5f) == 0.0f);
    }
}

TEST_CASE("a narrow cone still fades between its axis and its outer angle", "[client][lights][cone]") {
    const GpuLight light = buildSpotLight(0.0f, 1.0f);
    const float nearAxis = coneAttenuationAt(light, 0.25f);
    const float nearEdge = coneAttenuationAt(light, 0.75f);
    CHECK(nearAxis < 1.0f);
    CHECK(nearAxis > nearEdge);
    CHECK(nearEdge > 0.0f);
}

TEST_CASE("a cone whose inner angle meets or passes its outer angle has a hard edge at the outer angle", "[client][lights][cone]") {
    for (const float inner: {45.0f, 60.0f, 90.0f}) {
        INFO("inner " << inner);
        const GpuLight light = buildSpotLight(inner, 45.0f);
        REQUIRE(std::isfinite(light.coneScale));
        REQUIRE(std::isfinite(light.coneOffset));
        CHECK(coneAttenuationAt(light, 44.8f) == Catch::Approx(1.0f));
        CHECK(coneAttenuationAt(light, 45.01f) == 0.0f);
    }
}

TEST_CASE("a frame with no packet builds no lights, and a rebuild drops the previous frame's", "[client][lights]") {
    FramePacket packet;
    FrameView view;
    view.packet = &packet;
    addPointLight(packet, view, Mat4(1.0f), 800.0f, 10.0f);
    LightList list;
    list.build(view);
    REQUIRE(list.getLights().size() == 1);

    list.build(FrameView{});
    CHECK(list.getLights().empty());
}

TEST_CASE("the list holds the point lights, then the spot lights, each at its interpolated world's position", "[client][lights]") {
    FramePacket packet;
    FrameView view;
    view.packet = &packet;
    addSpotLight(packet, view, glm::translate(Mat4(1.0f), Vec3{0.0f, 5.0f, 0.0f}), 10.0f, 30.0f);
    addPointLight(packet, view, glm::translate(Mat4(1.0f), Vec3{1.0f, 2.0f, 3.0f}), 800.0f, 10.0f);
    addPointLight(packet, view, glm::translate(Mat4(1.0f), Vec3{-4.0f, 0.0f, 0.0f}), 400.0f, 5.0f);
    view.pointLightWorlds[0] = glm::translate(Mat4(1.0f), Vec3{7.0f, 0.0f, 0.0f});

    LightList list;
    list.build(view);
    REQUIRE(list.getLights().size() == 3);
    const GpuLight& first = list.getLights()[0];
    const GpuLight& second = list.getLights()[1];
    const GpuLight& spot = list.getLights()[2];
    CHECK(first.position.x == Catch::Approx(7.0f));
    CHECK(first.intensity.x == Catch::Approx(LightList::getPointIntensity(800.0f)));
    CHECK(first.inverseRangeSquared == Catch::Approx(1.0 / 100.0));
    CHECK(first.coneScale == 0.0f);
    CHECK(first.coneOffset == 1.0f);
    CHECK(second.position.x == Catch::Approx(-4.0f));
    CHECK(second.inverseRangeSquared == Catch::Approx(1.0 / 25.0));
    CHECK(spot.position.y == Catch::Approx(5.0f));
    CHECK(spot.intensity.x == Catch::Approx(LightList::getSpotIntensity(800.0f, SpotCone{10.0f, 30.0f})));
    CHECK(spot.coneScale == Catch::Approx(LightList::getConeScale(SpotCone{10.0f, 30.0f})));
    CHECK(spot.coneOffset == Catch::Approx(LightList::getConeOffset(SpotCone{10.0f, 30.0f}, spot.coneScale)));
}

TEST_CASE("a light's intensity is its colour times its candela", "[client][lights]") {
    FramePacket packet;
    FrameView view;
    view.packet = &packet;
    addPointLight(packet, view, Mat4(1.0f), 800.0f, 10.0f);
    packet.pointLights[0].light.color = Vec3{1.0f, 0.5f, 0.0f};

    LightList list;
    list.build(view);
    REQUIRE(list.getLights().size() == 1);
    const float candela = LightList::getPointIntensity(800.0f);
    CHECK(list.getLights()[0].intensity.x == Catch::Approx(candela));
    CHECK(list.getLights()[0].intensity.y == Catch::Approx(candela * 0.5f));
    CHECK(list.getLights()[0].intensity.z == 0.0f);
}

TEST_CASE("a light whose range is 0 reaches nothing and is left out", "[client][lights]") {
    FramePacket packet;
    FrameView view;
    view.packet = &packet;
    addPointLight(packet, view, Mat4(1.0f), 800.0f, 0.0f);
    addSpotLight(packet, view, Mat4(1.0f), 0.0f, 45.0f);
    packet.spotLights[0].light.range = 0.0f;
    addPointLight(packet, view, Mat4(1.0f), 800.0f, 3.0f);

    LightList list;
    list.build(view);
    REQUIRE(list.getLights().size() == 1);
    CHECK(list.getLights()[0].inverseRangeSquared == Catch::Approx(1.0 / 9.0));
}

TEST_CASE("a spot light whose entity is scaled to 0 along Z has no direction and is left out, and a point light scaled the same way still lights", "[client][lights]") {
    FramePacket packet;
    FrameView view;
    view.packet = &packet;
    const Mat4 flattened = glm::scale(Mat4(1.0f), Vec3{1.0f, 1.0f, 0.0f});
    addSpotLight(packet, view, flattened, 0.0f, 45.0f);
    addPointLight(packet, view, flattened, 800.0f, 10.0f);

    LightList list;
    list.build(view);
    REQUIRE(list.getLights().size() == 1);
    CHECK(list.getLights()[0].coneScale == 0.0f);
    CHECK(std::isfinite(list.getLights()[0].direction.z));
}

TEST_CASE("a spot light shines along its world's -Z, as a unit direction even when its entity is scaled", "[client][lights]") {
    FramePacket packet;
    FrameView view;
    view.packet = &packet;
    const Mat4 turned = glm::rotate(Mat4(1.0f), glm::radians(90.0f), Vec3{0.0f, 1.0f, 0.0f});
    addSpotLight(packet, view, glm::scale(turned, Vec3{3.0f, 3.0f, 3.0f}), 0.0f, 45.0f);

    LightList list;
    list.build(view);
    REQUIRE(list.getLights().size() == 1);
    const Vec3 direction = list.getLights()[0].direction;
    CHECK(lengthOf(direction) == Catch::Approx(1.0f));
    CHECK(direction.x == Catch::Approx(-1.0f));
    CHECK(direction.y == Catch::Approx(0.0f).margin(1e-5));
    CHECK(direction.z == Catch::Approx(0.0f).margin(1e-5));
}

TEST_CASE("a spot light's world blended column by column halfway through a quarter turn still gives a unit direction, halfway between the two", "[client][lights]") {
    const Mat4 from = Mat4(1.0f);
    const Mat4 to = glm::rotate(Mat4(1.0f), glm::radians(90.0f), Vec3{0.0f, 1.0f, 0.0f});
    Mat4 halfway = Mat4(1.0f);
    for (int column = 0; column < 4; column++) {
        halfway[column] = glm::mix(from[column], to[column], 0.5f);
    }
    REQUIRE(lengthOf(Vec3(halfway[2])) < 0.75f);

    FramePacket packet;
    FrameView view;
    view.packet = &packet;
    addSpotLight(packet, view, halfway, 0.0f, 45.0f);

    LightList list;
    list.build(view);
    REQUIRE(list.getLights().size() == 1);
    const Vec3 direction = list.getLights()[0].direction;
    const float diagonal = std::sqrt(0.5f);
    CHECK(lengthOf(direction) == Catch::Approx(1.0f));
    CHECK(direction.x == Catch::Approx(-diagonal));
    CHECK(direction.z == Catch::Approx(-diagonal));
}

TEST_CASE("a spot light's bounds pass through its point and its rim under 45 degrees, and sit on its rim's center from 45 up", "[client][lights][bounds]") {
    constexpr float RANGE = 10.0f;
    const Vec3 position{1.0f, 2.0f, 3.0f};
    const Vec3 direction{0.0f, 0.0f, -1.0f};
    struct Case {
        float outer;
        double radius;
        double distance;
    };
    const std::vector<Case> cases{
        {0.5f, RANGE / (2.0 * cosineOfDegrees(0.5)), RANGE / (2.0 * cosineOfDegrees(0.5))},
        {30.0f, RANGE / (2.0 * cosineOfDegrees(30.0)), RANGE / (2.0 * cosineOfDegrees(30.0))},
        {44.9f, RANGE / (2.0 * cosineOfDegrees(44.9)), RANGE / (2.0 * cosineOfDegrees(44.9))},
        {45.0f, RANGE * std::sqrt(0.5), RANGE * std::sqrt(0.5)},
        {45.1f, RANGE * std::sin(45.1 * PI / 180.0), RANGE * cosineOfDegrees(45.1)},
        {60.0f, RANGE * std::sin(60.0 * PI / 180.0), RANGE * 0.5},
        {90.0f, RANGE, 0.0},
    };
    for (const Case& expected: cases) {
        INFO("outer " << expected.outer);
        const LightBounds bounds = LightList::getSpotBounds(position, direction, RANGE, SpotCone{0.0f, expected.outer});
        CHECK(bounds.radius == Catch::Approx(expected.radius).epsilon(1e-4));
        CHECK(bounds.center.x == Catch::Approx(position.x));
        CHECK(bounds.center.y == Catch::Approx(position.y));
        CHECK(position.z - bounds.center.z == Catch::Approx(expected.distance).margin(1e-3));
    }
}

TEST_CASE("a spot light's bounds hold every point it reaches, whichever way it points, and are no larger than they must be", "[client][lights][bounds]") {
    constexpr float RANGE = 7.0f;
    const Vec3 position{-2.0f, 5.0f, 1.0f};
    for (const Vec3& axis: {Vec3{0.0f, -1.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}, Vec3{1.0f, 2.0f, -3.0f}, Vec3{-1.0f, 0.1f, 0.0f}}) {
        const Vec3 direction = glm::normalize(axis);
        const Vec3 helper = std::abs(direction.y) < 0.9f ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
        const Vec3 right = glm::normalize(glm::cross(direction, helper));
        const Vec3 up = glm::cross(right, direction);
        for (const float outer: {0.5f, 10.0f, 30.0f, 44.0f, 45.0f, 46.0f, 60.0f, 80.0f, 90.0f}) {
            INFO("direction " << direction.x << ", " << direction.y << ", " << direction.z << ", outer " << outer);
            const LightBounds bounds = LightList::getSpotBounds(position, direction, RANGE, SpotCone{0.0f, outer});
            float farthest = lengthOf(position - bounds.center);
            for (int ring = 0; ring <= 16; ring++) {
                const float angle = glm::radians(outer * static_cast<float>(ring) / 16.0f);
                for (int turn = 0; turn < 16; turn++) {
                    const float around = 2.0f * std::numbers::pi_v<float> * static_cast<float>(turn) / 16.0f;
                    const Vec3 ray = std::cos(angle) * direction + std::sin(angle) * (std::cos(around) * right + std::sin(around) * up);
                    farthest = std::max(farthest, lengthOf(position + RANGE * ray - bounds.center));
                }
            }
            CHECK(farthest <= bounds.radius * 1.0001f);
            CHECK(farthest >= bounds.radius * 0.9999f);
        }
    }
}

TEST_CASE("each light in the list carries its bounds: a point light's range around it, and a spot light's from the angle it is held to", "[client][lights][bounds]") {
    FramePacket packet;
    FrameView view;
    view.packet = &packet;
    addPointLight(packet, view, glm::translate(Mat4(1.0f), Vec3{1.0f, 2.0f, 3.0f}), 800.0f, 6.0f);
    const Mat4 turned = glm::rotate(glm::translate(Mat4(1.0f), Vec3{4.0f, 0.0f, 0.0f}), glm::radians(90.0f), Vec3{0.0f, 1.0f, 0.0f});
    addSpotLight(packet, view, glm::scale(turned, Vec3{3.0f, 3.0f, 3.0f}), 0.0f, 30.0f);
    addSpotLight(packet, view, turned, 0.0f, 120.0f);

    LightList list;
    list.build(view);
    REQUIRE(list.getLights().size() == 3);
    const GpuLight& point = list.getLights()[0];
    CHECK(point.boundsRadius == 6.0f);
    CHECK(point.boundsCenter == Vec3{1.0f, 2.0f, 3.0f});

    const float range = packet.spotLights[0].light.range;
    const GpuLight& narrow = list.getLights()[1];
    const double narrowRadius = range / (2.0 * cosineOfDegrees(30.0));
    CHECK(narrow.boundsRadius == Catch::Approx(narrowRadius));
    CHECK(narrow.boundsCenter.x == Catch::Approx(4.0 - narrowRadius));

    const GpuLight& widest = list.getLights()[2];
    CHECK(widest.boundsRadius == Catch::Approx(range));
    CHECK(widest.boundsCenter.x == Catch::Approx(4.0).margin(1e-3));
}
