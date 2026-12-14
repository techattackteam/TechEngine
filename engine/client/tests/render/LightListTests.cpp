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

#include <cmath>
#include <cstdint>
#include <numbers>

using TechEngine::Entity;
using TechEngine::FramePacket;
using TechEngine::FrameView;
using TechEngine::GpuLight;
using TechEngine::LightList;
using TechEngine::Mat4;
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

static float lengthOf(const Vec3& vector) {
    return glm::length(vector);
}

TEST_CASE("a point light's intensity is its lumens over 4 pi, and no lumens give no light", "[client][lights]") {
    CHECK(LightList::getPointIntensity(800.0f) == Catch::Approx(800.0 / (4.0 * PI)));
    CHECK(LightList::getPointIntensity(4.0f * std::numbers::pi_v<float>) == Catch::Approx(1.0));
    CHECK(LightList::getPointIntensity(0.0f) == 0.0f);
}

TEST_CASE("a spot light's intensity is its lumens over its cone's solid angle, so a narrower cone is brighter", "[client][lights]") {
    CHECK(LightList::getSpotIntensity(800.0f, 90.0f) == Catch::Approx(800.0 / (2.0 * PI)));
    CHECK(LightList::getSpotIntensity(800.0f, 60.0f) == Catch::Approx(800.0 / PI));
    CHECK(LightList::getSpotIntensity(800.0f, 45.0f) == Catch::Approx(800.0 / (2.0 * PI * (1.0 - cosineOfDegrees(45.0)))));
    CHECK(LightList::getSpotIntensity(800.0f, 20.0f) > LightList::getSpotIntensity(800.0f, 45.0f));
    CHECK(LightList::getSpotIntensity(0.0f, 45.0f) == 0.0f);
}

TEST_CASE("a spot light whose outer angle is under the minimum is as bright as one at the minimum, and finite at 0", "[client][lights]") {
    const float atMinimum = LightList::getSpotIntensity(800.0f, LightList::MIN_SPOT_OUTER_ANGLE);
    CHECK(std::isfinite(atMinimum));
    CHECK(LightList::getSpotIntensity(800.0f, 0.0f) == Catch::Approx(atMinimum));
    CHECK(LightList::getSpotIntensity(800.0f, LightList::MIN_SPOT_OUTER_ANGLE / 2.0f) == Catch::Approx(atMinimum));
}

TEST_CASE("the cone's scale and offset make its term 1 at the inner angle and 0 at the outer", "[client][lights]") {
    const float scale = LightList::getConeScale(20.0f, 45.0f);
    const float offset = LightList::getConeOffset(45.0f, scale);
    CHECK(scale == Catch::Approx(1.0 / (cosineOfDegrees(20.0) - cosineOfDegrees(45.0))));
    CHECK(offset == Catch::Approx(-cosineOfDegrees(45.0) * scale));
    CHECK(cosineOfDegrees(20.0) * scale + offset == Catch::Approx(1.0));
    CHECK(cosineOfDegrees(45.0) * scale + offset == Catch::Approx(0.0).margin(1e-5));
    CHECK(cosineOfDegrees(32.5) * scale + offset > 0.0);
    CHECK(cosineOfDegrees(32.5) * scale + offset < 1.0);
}

TEST_CASE("a cone whose inner angle meets or passes its outer angle has a hard edge, not a division by zero", "[client][lights]") {
    CHECK(LightList::getConeScale(45.0f, 45.0f) == Catch::Approx(1000.0));
    CHECK(LightList::getConeScale(60.0f, 45.0f) == Catch::Approx(1000.0));
    CHECK(std::isfinite(LightList::getConeOffset(45.0f, LightList::getConeScale(45.0f, 45.0f))));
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
    CHECK(spot.intensity.x == Catch::Approx(LightList::getSpotIntensity(800.0f, 30.0f)));
    CHECK(spot.coneScale == Catch::Approx(LightList::getConeScale(10.0f, 30.0f)));
    CHECK(spot.coneOffset == Catch::Approx(LightList::getConeOffset(30.0f, spot.coneScale)));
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
