#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/components/light/PointLight.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <render/FramePacketPool.hpp>
#include <render/FrameView.hpp>
#include <render/PacketHistory.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using TechEngine::Clock;
using TechEngine::Entity;
using TechEngine::FramePacket;
using TechEngine::FramePacketPool;
using TechEngine::FrameView;
using TechEngine::Mat4;
using TechEngine::NO_PREVIOUS_INSTANCE;
using TechEngine::PacketHistory;
using TechEngine::PacketInstance;
using TechEngine::PacketLight;
using TechEngine::Vec4;

static std::unique_ptr<FramePacket> packetAt(FramePacketPool& pool, std::uint64_t tick, std::chrono::milliseconds time, float color, std::uint64_t sequence = 0) {
    std::unique_ptr<FramePacket> packet = pool.acquire();
    REQUIRE(packet != nullptr);
    packet->tick = tick;
    packet->tickTime = Clock::TimePoint{time};
    packet->fixedDeltaTime = 0.1;
    packet->timeline = 1;
    packet->sequence = sequence;
    packet->clearColor.fill(color);
    return packet;
}

static FrameView frameAt(PacketHistory& history, std::chrono::milliseconds now, const TechEngine::InputState& input = {}) {
    FrameView view;
    history.prepareFrame(Clock::TimePoint{now}, input, view);
    return view;
}

static Mat4 translationX(float x) {
    Mat4 world = Mat4(1.0f);
    world[3] = Vec4(x, 0.0f, 0.0f, 1.0f);
    return world;
}

static void setMainCamera(FramePacket& packet, Entity entity, const Mat4& world, const TechEngine::Camera& settings = {}) {
    TechEngine::PacketSceneCamera camera;
    camera.entity = entity;
    camera.camera.world = world;
    camera.camera.settings = settings;
    packet.cameras.push_back(camera);
    packet.hasMainCamera = true;
    packet.mainCamera = static_cast<std::uint32_t>(packet.cameras.size() - 1);
}

static void setMainCamera(FramePacket& packet, Entity entity, float x) {
    setMainCamera(packet, entity, translationX(x));
}

static Mat4 yawDegrees(float degrees, float x = 0.0f) {
    Mat4 world = glm::rotate(Mat4(1.0f), glm::radians(degrees), TechEngine::Vec3{0.0f, 1.0f, 0.0f});
    world[3] = Vec4(x, 0.0f, 0.0f, 1.0f);
    return world;
}

static void addInstance(FramePacket& packet, Entity entity) {
    PacketInstance instance;
    instance.entity = entity;
    packet.instances.push_back(instance);
}

TEST_CASE("render history interpolates actual timestamp gaps and holds endpoints", "[client][history]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    CHECK(frameAt(history, 0ms).packet == nullptr);
    history.acquire(packetAt(pool, 100, 1000ms, 0.0F));
    CHECK(history.alpha(Clock::TimePoint{1150ms}) == 1.0);
    history.acquire(packetAt(pool, 103, 1300ms, 1.0F));
    CHECK(history.alpha(Clock::TimePoint{1250ms}) == Catch::Approx(0.5));
    CHECK(frameAt(history, 1250ms).clearColor[0] == Catch::Approx(0.5));
    CHECK(history.alpha(Clock::TimePoint{1000ms}) == 0.0);
    CHECK(history.alpha(Clock::TimePoint{9000ms}) == 1.0);
    history.acquire(packetAt(pool, 103, 1300ms, 0.2F));
    history.acquire(packetAt(pool, 102, 1200ms, 0.2F));
    CHECK(frameAt(history, 1250ms).clearColor[0] == Catch::Approx(0.5));
    CHECK(pool.getAvailableCount() == 2);
}

TEST_CASE("render history resets on a timeline change and ignores stale generations", "[client][history]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    history.acquire(packetAt(pool, 100, 1000ms, 0.0F));
    history.acquire(packetAt(pool, 103, 1300ms, 1.0F));
    std::unique_ptr<FramePacket> reset = packetAt(pool, 0, 2000ms, 0.25F);
    reset->timeline = 2;
    history.acquire(std::move(reset));
    history.acquire(packetAt(pool, 999, 9000ms, 1.0F));
    CHECK(history.alpha(Clock::TimePoint{2100ms}) == 1.0);
    CHECK(frameAt(history, 2100ms).clearColor[0] == 0.25F);
    CHECK(pool.getAvailableCount() == 3);
}

TEST_CASE("latest cumulative look survives skipped reads without double application", "[client][history][input]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> first = packetAt(pool, 1, 1000ms, 0.0F);
    first->input.focusGeneration = 1;
    first->input.sequence = 10;
    first->input.lookX = 5.0;
    auto input = first->input;
    history.acquire(std::move(first));
    input.sequence = 12;
    input.lookX = 9.0;
    CHECK(frameAt(history, 1100ms, input).input.lookX == 9.0);
    CHECK(frameAt(history, 1100ms, input).input.lookX == 9.0);
    std::unique_ptr<FramePacket> second = packetAt(pool, 2, 1100ms, 0.0F);
    second->input = input;
    history.acquire(std::move(second));
    CHECK(frameAt(history, 1200ms, input).input.lookX == 9.0);
    input.focusGeneration++;
    input.sequence++;
    input.lookX = 0.0;
    CHECK(frameAt(history, 1200ms, input).input.lookX == 0.0);
}

TEST_CASE("an edit at the current tick replaces the current packet and keeps the previous one", "[client][history]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    history.acquire(packetAt(pool, 1, 1000ms, 0.0F, 1));
    history.acquire(packetAt(pool, 2, 1100ms, 1.0F, 2));
    REQUIRE(pool.getAvailableCount() == 2);

    history.acquire(packetAt(pool, 2, 1100ms, 0.5F, 3));
    CHECK(pool.getAvailableCount() == 2);
    const FrameView view = frameAt(history, 1150ms);
    REQUIRE(view.packet != nullptr);
    CHECK(view.packet->sequence == 3);
    CHECK(view.clearColor[0] == Catch::Approx(0.25));
}

TEST_CASE("a packet at the current tick with an older or equal sequence is dropped", "[client][history]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    history.acquire(packetAt(pool, 1, 1000ms, 0.0F, 1));
    history.acquire(packetAt(pool, 2, 1100ms, 1.0F, 3));

    history.acquire(packetAt(pool, 2, 1100ms, 0.5F, 3));
    history.acquire(packetAt(pool, 2, 1100ms, 0.5F, 2));
    CHECK(pool.getAvailableCount() == 2);
    const FrameView view = frameAt(history, 9000ms);
    REQUIRE(view.packet != nullptr);
    CHECK(view.packet->sequence == 3);
    CHECK(view.clearColor[0] == 1.0F);
}

TEST_CASE("every edit of a Stopped editor reaches the frame although the tick stays at zero", "[client][history]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    for (std::uint64_t sequence = 1; sequence <= 5; sequence++) {
        history.acquire(packetAt(pool, 0, 0ms, static_cast<float>(sequence), sequence));
        const FrameView view = frameAt(history, 500ms);
        REQUIRE(view.packet != nullptr);
        CHECK(view.packet->sequence == sequence);
        CHECK(view.clearColor[0] == static_cast<float>(sequence));
    }
    CHECK(pool.getAvailableCount() == 3);
}

TEST_CASE("the history hands out its previous and current packets, and null for an entry it does not hold", "[client][history]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    REQUIRE(history.getPackets() == std::array<const FramePacket*, 2>{nullptr, nullptr});

    std::unique_ptr<FramePacket> first = packetAt(pool, 1, 1000ms, 0.0F);
    const FramePacket* firstPacket = first.get();
    history.acquire(std::move(first));
    CHECK(history.getPackets() == std::array<const FramePacket*, 2>{nullptr, firstPacket});

    std::unique_ptr<FramePacket> second = packetAt(pool, 2, 1100ms, 1.0F);
    const FramePacket* secondPacket = second.get();
    history.acquire(std::move(second));
    CHECK(history.getPackets() == std::array<const FramePacket*, 2>{firstPacket, secondPacket});

    std::unique_ptr<FramePacket> edit = packetAt(pool, 2, 1100ms, 0.5F, 1);
    const FramePacket* editPacket = edit.get();
    history.acquire(std::move(edit));
    CHECK(history.getPackets() == std::array<const FramePacket*, 2>{firstPacket, editPacket});
}

static std::vector<std::uint32_t> previousInstancesOf(const FrameView& view) {
    return {view.previousInstances.begin(), view.previousInstances.end()};
}

template<typename Light>
static void addLight(std::vector<PacketLight<Light>>& lights, Entity entity, const Mat4& world) {
    PacketLight<Light> light;
    light.entity = entity;
    light.world = world;
    lights.push_back(light);
}

TEST_CASE("before any packet the frame has nothing to draw", "[client][history][instances]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    const FrameView view = frameAt(history, 1000ms);
    CHECK(view.packet == nullptr);
    CHECK(view.previousPacket == nullptr);
    CHECK(view.previousInstances.empty());
    CHECK_FALSE(view.hasCamera);
}

TEST_CASE("with one packet no instance has a previous one, and the blend is the current packet's end", "[client][history][instances]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> only = packetAt(pool, 1, 1000ms, 0.0F);
    addInstance(*only, Entity{1, 0});
    addInstance(*only, Entity{2, 0});
    history.acquire(std::move(only));

    const FrameView view = frameAt(history, 1050ms);
    CHECK(view.previousPacket == nullptr);
    CHECK(previousInstancesOf(view) == std::vector<std::uint32_t>{NO_PREVIOUS_INSTANCE, NO_PREVIOUS_INSTANCE});
    CHECK(view.blend == 1.0f);
}

TEST_CASE("an instance in both packets is matched by entity rather than by position, and the frame holds both packets and the blend between them", "[client][history][instances]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    addInstance(*previous, Entity{1, 0});
    addInstance(*previous, Entity{2, 0});
    history.acquire(std::move(previous));
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    addInstance(*current, Entity{2, 0});
    addInstance(*current, Entity{1, 0});
    history.acquire(std::move(current));

    const FrameView view = frameAt(history, 1150ms);
    REQUIRE(view.packet != nullptr);
    REQUIRE(view.previousPacket != nullptr);
    CHECK(view.packet->tick == 2);
    CHECK(view.previousPacket->tick == 1);
    CHECK(previousInstancesOf(view) == std::vector<std::uint32_t>{1, 0});
    CHECK(view.blend == Catch::Approx(0.5f));
}

TEST_CASE("an instance that appears has no previous one, and one that vanishes is matched by nothing", "[client][history][instances]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    addInstance(*previous, Entity{1, 0});
    addInstance(*previous, Entity{9, 0});
    history.acquire(std::move(previous));
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    addInstance(*current, Entity{3, 0});
    addInstance(*current, Entity{1, 0});
    history.acquire(std::move(current));

    const FrameView view = frameAt(history, 1150ms);
    CHECK(previousInstancesOf(view) == std::vector<std::uint32_t>{NO_PREVIOUS_INSTANCE, 0});
}

TEST_CASE("an entity reused with a new generation is a new instance, not the old one moved", "[client][history][instances]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    addInstance(*previous, Entity{4, 0});
    history.acquire(std::move(previous));
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    addInstance(*current, Entity{4, 1});
    history.acquire(std::move(current));

    const FrameView view = frameAt(history, 1150ms);
    CHECK(previousInstancesOf(view) == std::vector<std::uint32_t>{NO_PREVIOUS_INSTANCE});
}

TEST_CASE("every instance finds its own previous one when the order is reversed, shifted by an earlier insert, or shortened by a removal", "[client][history][instances]") {
    constexpr std::uint32_t COUNT = 1000;
    std::vector<std::uint32_t> before(COUNT);
    for (std::uint32_t i = 0; i < COUNT; i++) {
        before[i] = i;
    }
    std::vector<std::uint32_t> after = before;
    SECTION("reversed") {
        std::ranges::reverse(after);
    }
    SECTION("shifted by an insert at the front") {
        after.insert(after.begin(), COUNT);
    }
    SECTION("shortened by a removal at the front") {
        after.erase(after.begin());
    }

    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    for (const std::uint32_t index: before) {
        addInstance(*previous, Entity{index, 3});
    }
    history.acquire(std::move(previous));
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    for (const std::uint32_t index: after) {
        addInstance(*current, Entity{index, 3});
    }
    history.acquire(std::move(current));

    const FrameView view = frameAt(history, 1150ms);
    REQUIRE(view.previousInstances.size() == after.size());
    std::size_t wrong = 0;
    for (std::size_t i = 0; i < after.size(); i++) {
        const std::uint32_t expected = after[i] < COUNT ? after[i] : NO_PREVIOUS_INSTANCE;
        wrong += view.previousInstances[i] == expected ? 0 : 1;
    }
    CHECK(wrong == 0);
}

TEST_CASE("an edit at the current tick is matched against the previous packet, not the packet it replaces", "[client][history][instances]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F, 1);
    addInstance(*previous, Entity{1, 0});
    addInstance(*previous, Entity{2, 0});
    history.acquire(std::move(previous));
    std::unique_ptr<FramePacket> replaced = packetAt(pool, 2, 1100ms, 0.0F, 2);
    addInstance(*replaced, Entity{3, 0});
    addInstance(*replaced, Entity{2, 0});
    addInstance(*replaced, Entity{1, 0});
    history.acquire(std::move(replaced));
    REQUIRE(previousInstancesOf(frameAt(history, 1150ms)) == std::vector<std::uint32_t>{NO_PREVIOUS_INSTANCE, 1, 0});

    std::unique_ptr<FramePacket> edit = packetAt(pool, 2, 1100ms, 0.0F, 3);
    addInstance(*edit, Entity{3, 0});
    addInstance(*edit, Entity{1, 0});
    history.acquire(std::move(edit));

    CHECK(previousInstancesOf(frameAt(history, 1150ms)) == std::vector<std::uint32_t>{NO_PREVIOUS_INSTANCE, 0});
}

TEST_CASE("a new timeline leaves no instance matched, and a dropped packet leaves the matches as they were", "[client][history][instances]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    addInstance(*previous, Entity{1, 0});
    addInstance(*previous, Entity{2, 0});
    history.acquire(std::move(previous));
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    addInstance(*current, Entity{2, 0});
    history.acquire(std::move(current));
    REQUIRE(previousInstancesOf(frameAt(history, 1150ms)) == std::vector<std::uint32_t>{1});

    history.acquire(packetAt(pool, 1, 1000ms, 0.0F));
    CHECK(previousInstancesOf(frameAt(history, 1150ms)) == std::vector<std::uint32_t>{1});

    std::unique_ptr<FramePacket> reset = packetAt(pool, 3, 1200ms, 0.0F);
    reset->timeline = 2;
    reset->instances.clear();
    addInstance(*reset, Entity{2, 0});
    history.acquire(std::move(reset));
    const FrameView view = frameAt(history, 1250ms);
    CHECK(view.previousPacket == nullptr);
    CHECK(previousInstancesOf(view) == std::vector<std::uint32_t>{NO_PREVIOUS_INSTANCE});
    CHECK(view.blend == 1.0f);
}

TEST_CASE("the frame view reuses its light buffer when the light count drops", "[client][history][lights]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> many = packetAt(pool, 1, 1000ms, 0.0F);
    for (std::uint32_t i = 0; i < 64; i++) {
        addLight(many->pointLights, Entity{i, 0}, translationX(static_cast<float>(i)));
    }
    history.acquire(std::move(many));
    FrameView view;
    history.prepareFrame(Clock::TimePoint{1000ms}, {}, view);
    REQUIRE(view.pointLightWorlds.size() == 64);

    std::unique_ptr<FramePacket> few = packetAt(pool, 2, 1100ms, 0.0F);
    addLight(few->pointLights, Entity{0, 0}, translationX(0.0f));
    history.acquire(std::move(few));
    history.prepareFrame(Clock::TimePoint{9000ms}, {}, view);
    CHECK(view.pointLightWorlds.size() == 1);
    CHECK(view.pointLightWorlds.capacity() >= 64);
}

TEST_CASE("the camera's world is interpolated between the two packets", "[client][history][camera]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    setMainCamera(*previous, Entity{1, 0}, 0.0f);
    history.acquire(std::move(previous));
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    setMainCamera(*current, Entity{1, 0}, 10.0f);
    history.acquire(std::move(current));

    const FrameView view = frameAt(history, 1150ms);
    CHECK(view.hasCamera);
    CHECK(view.camera.world[3].x == Catch::Approx(5.0f));
}

TEST_CASE("a packet with no camera gives a frame with no camera", "[client][history][camera]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    setMainCamera(*previous, Entity{1, 0}, 0.0f);
    history.acquire(std::move(previous));
    history.acquire(packetAt(pool, 2, 1100ms, 0.0F));

    CHECK_FALSE(frameAt(history, 1150ms).hasCamera);
}

TEST_CASE("the frame's camera is the packet's main one, not the first in its camera list", "[client][history][camera]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> only = packetAt(pool, 1, 1000ms, 0.0F);
    TechEngine::PacketSceneCamera side;
    side.entity = Entity{2, 0};
    side.camera.world = translationX(-4.0f);
    only->cameras.push_back(side);
    setMainCamera(*only, Entity{1, 0}, 6.0f);
    history.acquire(std::move(only));

    const FrameView view = frameAt(history, 1050ms);
    REQUIRE(view.hasCamera);
    CHECK(view.camera.world[3].x == 6.0f);
}

TEST_CASE("a camera whose cut count differs between packets snaps to the current packet, even when the count skipped a dropped packet's cut", "[client][history][camera]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    TechEngine::Camera before;
    before.verticalFieldOfView = 40.0f;
    before.exposure = 0.0f;
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    setMainCamera(*previous, Entity{1, 0}, translationX(0.0f), before);
    history.acquire(std::move(previous));
    TechEngine::Camera after = before;
    after.verticalFieldOfView = 80.0f;
    after.exposure = 10.0f;
    after.cutCount = 2;
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    setMainCamera(*current, Entity{1, 0}, translationX(10.0f), after);
    history.acquire(std::move(current));

    const FrameView view = frameAt(history, 1150ms);
    REQUIRE(view.hasCamera);
    CHECK(view.camera.world[3].x == 10.0f);
    CHECK(view.camera.settings.verticalFieldOfView == 80.0f);
    CHECK(view.camera.settings.exposure == 10.0f);
    CHECK(view.camera.settings.cutCount == 2);
}

TEST_CASE("a switch to another main camera snaps to it instead of blending the two cameras", "[client][history][camera]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    setMainCamera(*previous, Entity{1, 0}, 0.0f);
    history.acquire(std::move(previous));
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    setMainCamera(*current, Entity{2, 0}, 10.0f);
    history.acquire(std::move(current));

    const FrameView view = frameAt(history, 1150ms);
    REQUIRE(view.hasCamera);
    CHECK(view.camera.world[3].x == 10.0f);
}

TEST_CASE("a camera that continues blends its field of view and exposure and takes every other setting from the current packet", "[client][history][camera]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    TechEngine::Camera before;
    before.verticalFieldOfView = 40.0f;
    before.exposure = 0.0f;
    before.nearPlane = 0.1f;
    before.cutCount = 3;
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    setMainCamera(*previous, Entity{1, 0}, translationX(0.0f), before);
    history.acquire(std::move(previous));
    TechEngine::Camera after = before;
    after.verticalFieldOfView = 80.0f;
    after.exposure = 10.0f;
    after.nearPlane = 0.5f;
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    setMainCamera(*current, Entity{1, 0}, translationX(10.0f), after);
    history.acquire(std::move(current));

    const FrameView view = frameAt(history, 1150ms);
    REQUIRE(view.hasCamera);
    CHECK(view.camera.world[3].x == Catch::Approx(5.0f));
    CHECK(view.camera.settings.verticalFieldOfView == Catch::Approx(60.0f));
    CHECK(view.camera.settings.exposure == Catch::Approx(5.0f));
    CHECK(view.camera.settings.nearPlane == 0.5f);
}

TEST_CASE("a camera turning between two packets keeps unit-length axes halfway, unlike a blended light", "[client][history][camera]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    setMainCamera(*previous, Entity{1, 0}, yawDegrees(0.0f, 0.0f));
    history.acquire(std::move(previous));
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    setMainCamera(*current, Entity{1, 0}, yawDegrees(90.0f, 10.0f));
    history.acquire(std::move(current));

    const FrameView view = frameAt(history, 1150ms);
    REQUIRE(view.hasCamera);
    for (int column = 0; column < 3; column++) {
        CHECK(glm::length(TechEngine::Vec3(view.camera.world[column])) == Catch::Approx(1.0f));
    }
    const TechEngine::Vec3 axis = TechEngine::Vec3(view.camera.world[2]);
    CHECK(axis.x == Catch::Approx(0.70710678f));
    CHECK(axis.z == Catch::Approx(0.70710678f));
    CHECK(view.camera.world[3].x == Catch::Approx(5.0f));
    CHECK(view.camera.world[3].w == Catch::Approx(1.0f));
}

TEST_CASE("a camera turning across the half turn takes the short way round", "[client][history][camera]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    setMainCamera(*previous, Entity{1, 0}, yawDegrees(170.0f));
    history.acquire(std::move(previous));
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    setMainCamera(*current, Entity{1, 0}, yawDegrees(-170.0f));
    history.acquire(std::move(current));

    const FrameView view = frameAt(history, 1150ms);
    REQUIRE(view.hasCamera);
    const TechEngine::Vec3 axis = TechEngine::Vec3(view.camera.world[2]);
    CHECK(axis.x == Catch::Approx(0.0f).margin(1e-5));
    CHECK(axis.z == Catch::Approx(-1.0f));
}

TEST_CASE("a light of each kind in both packets is interpolated, matched by entity rather than by position", "[client][history][lights]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    addLight(previous->directionalLights, Entity{1, 0}, translationX(0.0f));
    addLight(previous->pointLights, Entity{2, 0}, translationX(0.0f));
    addLight(previous->pointLights, Entity{3, 0}, translationX(10.0f));
    addLight(previous->spotLights, Entity{4, 0}, translationX(-10.0f));
    history.acquire(std::move(previous));
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    addLight(current->directionalLights, Entity{1, 0}, translationX(4.0f));
    addLight(current->pointLights, Entity{3, 0}, translationX(20.0f));
    addLight(current->pointLights, Entity{2, 0}, translationX(10.0f));
    addLight(current->spotLights, Entity{4, 0}, translationX(-20.0f));
    history.acquire(std::move(current));

    const FrameView view = frameAt(history, 1150ms);
    REQUIRE(view.directionalLightWorlds.size() == 1);
    REQUIRE(view.pointLightWorlds.size() == 2);
    REQUIRE(view.spotLightWorlds.size() == 1);
    CHECK(view.directionalLightWorlds[0][3].x == Catch::Approx(2.0f));
    CHECK(view.pointLightWorlds[0][3].x == Catch::Approx(15.0f));
    CHECK(view.pointLightWorlds[1][3].x == Catch::Approx(5.0f));
    CHECK(view.spotLightWorlds[0][3].x == Catch::Approx(-15.0f));
}

TEST_CASE("a light that appears takes its current world, and one that vanishes leaves no world behind", "[client][history][lights]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    addLight(previous->pointLights, Entity{1, 0}, translationX(0.0f));
    addLight(previous->spotLights, Entity{9, 0}, translationX(50.0f));
    history.acquire(std::move(previous));
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    addLight(current->pointLights, Entity{5, 0}, translationX(30.0f));
    addLight(current->pointLights, Entity{1, 0}, translationX(10.0f));
    history.acquire(std::move(current));

    const FrameView view = frameAt(history, 1150ms);
    REQUIRE(view.pointLightWorlds.size() == 2);
    CHECK(view.pointLightWorlds[0][3].x == 30.0f);
    CHECK(view.pointLightWorlds[1][3].x == Catch::Approx(5.0f));
    CHECK(view.spotLightWorlds.empty());
}

TEST_CASE("a light entity reused with a new generation is a new light, not the old one moved", "[client][history][lights]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    addLight(previous->spotLights, Entity{4, 0}, translationX(0.0f));
    history.acquire(std::move(previous));
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    addLight(current->spotLights, Entity{4, 1}, translationX(10.0f));
    history.acquire(std::move(current));

    const FrameView view = frameAt(history, 1150ms);
    REQUIRE(view.spotLightWorlds.size() == 1);
    CHECK(view.spotLightWorlds[0][3].x == 10.0f);
}

TEST_CASE("a light keeps its own world when only one packet is held, and the frame drops every light world once the lights are gone", "[client][history][lights]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> only = packetAt(pool, 1, 1000ms, 0.0F);
    addLight(only->pointLights, Entity{1, 0}, translationX(3.0f));
    addLight(only->directionalLights, Entity{2, 0}, translationX(6.0f));
    history.acquire(std::move(only));

    FrameView view;
    history.prepareFrame(Clock::TimePoint{1050ms}, {}, view);
    REQUIRE(view.pointLightWorlds.size() == 1);
    REQUIRE(view.directionalLightWorlds.size() == 1);
    CHECK(view.pointLightWorlds[0][3].x == 3.0f);
    CHECK(view.directionalLightWorlds[0][3].x == 6.0f);

    history.acquire(packetAt(pool, 2, 1100ms, 0.0F));
    history.prepareFrame(Clock::TimePoint{1150ms}, {}, view);
    CHECK(view.pointLightWorlds.empty());
    CHECK(view.directionalLightWorlds.empty());
}

TEST_CASE("a light turning between two packets is blended column by column, so its world's -Z axis is shorter than 1 halfway", "[client][history][lights]") {
    FramePacketPool pool;
    PacketHistory history{pool};
    std::unique_ptr<FramePacket> previous = packetAt(pool, 1, 1000ms, 0.0F);
    addLight(previous->spotLights, Entity{1, 0}, Mat4(1.0f));
    history.acquire(std::move(previous));
    std::unique_ptr<FramePacket> current = packetAt(pool, 2, 1100ms, 0.0F);
    addLight(current->spotLights, Entity{1, 0}, glm::rotate(Mat4(1.0f), glm::radians(90.0f), TechEngine::Vec3{0.0f, 1.0f, 0.0f}));
    history.acquire(std::move(current));

    const FrameView view = frameAt(history, 1150ms);
    REQUIRE(view.spotLightWorlds.size() == 1);
    const TechEngine::Vec3 axis = TechEngine::Vec3(view.spotLightWorlds[0][2]);
    CHECK(axis.x == Catch::Approx(0.5f));
    CHECK(axis.z == Catch::Approx(0.5f));
}
