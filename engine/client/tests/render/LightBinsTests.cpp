#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/client/render/FramePacket.hpp>

#include <render/LightBins.hpp>
#include <render/LightList.hpp>

#include <catch2/catch_test_macros.hpp>
#include <glm/common.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

using TechEngine::GpuLight;
using TechEngine::LightBins;
using TechEngine::Mat4;
using TechEngine::PacketCamera;
using TechEngine::Vec3;
using TechEngine::Vec4;

static constexpr std::uint32_t LAST_BIN = LightBins::BIN_COUNT - 1;

// From 1 to 256 metres the bins split each doubling of the depth into 32.
static PacketCamera makeCamera(const float nearPlane = 1.0f, const float farPlane = 256.0f) {
    PacketCamera camera;
    camera.settings.nearPlane = nearPlane;
    camera.settings.farPlane = farPlane;
    return camera;
}

static GpuLight makeLight(const Vec3& center, const float radius) {
    GpuLight light;
    light.position = center;
    light.boundsCenter = center;
    light.boundsRadius = radius;
    return light;
}

// A light straight ahead of a camera that is not moved, covering these depths.
static GpuLight lightBetween(const float nearest, const float farthest) {
    return makeLight(Vec3{0.0f, 0.0f, -(nearest + farthest) * 0.5f}, (farthest - nearest) * 0.5f);
}

static std::vector<std::uint32_t> binsHolding(const LightBins& bins, const std::size_t light, const std::size_t lightCount) {
    const std::uint32_t words = LightBins::getWordCount(lightCount);
    REQUIRE(bins.getMasks().size() == static_cast<std::size_t>(LightBins::BIN_COUNT) * words);
    std::vector<std::uint32_t> holding;
    for (std::uint32_t bin = 0; bin < LightBins::BIN_COUNT; bin++) {
        const std::uint32_t word = bins.getMasks()[static_cast<std::size_t>(bin) * words + light / 32];
        if ((word >> (light % 32) & 1u) != 0) {
            holding.push_back(bin);
        }
    }
    return holding;
}

static std::vector<std::uint32_t> binsFrom(const std::uint32_t first, const std::uint32_t last) {
    std::vector<std::uint32_t> range;
    for (std::uint32_t bin = first; bin <= last; bin++) {
        range.push_back(bin);
    }
    return range;
}

static std::vector<std::uint32_t> binsOfOne(const GpuLight& light, const PacketCamera& camera) {
    LightBins bins;
    bins.build(std::vector<GpuLight>{light}, camera);
    return binsHolding(bins, 0, 1);
}

TEST_CASE("a mask has one word per 32 lights, rounded up", "[client][lights][bins]") {
    CHECK(LightBins::getWordCount(0) == 0);
    CHECK(LightBins::getWordCount(1) == 1);
    CHECK(LightBins::getWordCount(32) == 1);
    CHECK(LightBins::getWordCount(33) == 2);
    CHECK(LightBins::getWordCount(4096) == 128);
}

TEST_CASE("the bins split the depth evenly by logarithm, and a depth outside the clip planes takes the first or the last bin", "[client][lights][bins]") {
    LightBins bins;
    bins.build(std::vector<GpuLight>{lightBetween(4.0f, 8.0f)}, makeCamera());

    CHECK(bins.findBin(1.01f) == 0);
    CHECK(bins.findBin(1.5f) == 18);
    CHECK(bins.findBin(3.0f) == 50);
    CHECK(bins.findBin(6.0f) == 82);
    CHECK(bins.findBin(200.0f) == 244);
    CHECK(bins.findBin(255.0f) == LAST_BIN);
    CHECK(bins.findBin(0.5f) == 0);
    CHECK(bins.findBin(0.0f) == 0);
    CHECK(bins.findBin(10000.0f) == LAST_BIN);

    bins.build(std::vector<GpuLight>{lightBetween(4.0f, 8.0f)}, makeCamera(0.1f, 1000.0f));
    CHECK(bins.findBin(0.15f) == 11);
    CHECK(bins.findBin(10.1f) == 128);
    CHECK(bins.findBin(850.0f) == 251);
}

TEST_CASE("with no lights the bins hold no masks and split the depth the same as with one", "[client][lights][bins]") {
    LightBins empty;
    LightBins filled;
    empty.build(std::vector<GpuLight>{}, makeCamera());
    filled.build(std::vector<GpuLight>{lightBetween(4.0f, 8.0f)}, makeCamera());

    CHECK(empty.getMasks().empty());
    CHECK(empty.getScale() > 0.0f);
    CHECK(empty.getScale() == filled.getScale());
    CHECK(empty.getOffset() == filled.getOffset());
}

TEST_CASE("a light is in each bin from its nearest depth to its farthest, and in no other", "[client][lights][bins]") {
    CHECK(binsOfOne(lightBetween(4.05f, 8.1f), makeCamera()) == binsFrom(64, 96));
    CHECK(binsOfOne(lightBetween(3.0f, 3.01f), makeCamera()) == binsFrom(50, 50));
}

TEST_CASE("a light that crosses a clip plane is in the bins up to it, and one around the whole view is in all of them", "[client][lights][bins]") {
    CHECK(binsOfOne(lightBetween(0.5f, 4.05f), makeCamera()) == binsFrom(0, 64));
    CHECK(binsOfOne(lightBetween(229.0f, 300.0f), makeCamera()) == binsFrom(250, LAST_BIN));
    // The camera is inside the first, and the second is centred behind it.
    CHECK(binsOfOne(makeLight(Vec3(0.0f), 4.05f), makeCamera()) == binsFrom(0, 64));
    CHECK(binsOfOne(makeLight(Vec3{0.0f, 0.0f, 10.0f}, 14.05f), makeCamera()) == binsFrom(0, 64));
    CHECK(binsOfOne(makeLight(Vec3{0.0f, 0.0f, -100.0f}, 1000.0f), makeCamera()) == binsFrom(0, LAST_BIN));
}

TEST_CASE("a light behind the camera, closer than the near plane or past the far plane is in no bin", "[client][lights][bins]") {
    CHECK(binsOfOne(makeLight(Vec3{0.0f, 0.0f, 20.0f}, 5.0f), makeCamera()).empty());
    CHECK(binsOfOne(lightBetween(0.25f, 0.75f), makeCamera()).empty());
    CHECK(binsOfOne(lightBetween(280.0f, 300.0f), makeCamera()).empty());
}

TEST_CASE("each light has its own bit, past the first word too, and a rebuild drops the lights before it", "[client][lights][bins]") {
    std::vector<GpuLight> lights(70, lightBetween(280.0f, 300.0f));
    lights[0] = lightBetween(4.05f, 8.1f);
    lights[31] = lightBetween(3.0f, 3.01f);
    lights[32] = lightBetween(4.05f, 8.1f);
    lights[69] = lightBetween(0.5f, 4.05f);
    LightBins bins;
    bins.build(lights, makeCamera());

    for (std::size_t i = 0; i < lights.size(); i++) {
        CAPTURE(i);
        const std::vector<std::uint32_t> holding = binsHolding(bins, i, lights.size());
        if (i == 0 || i == 32) {
            CHECK(holding == binsFrom(64, 96));
        } else if (i == 31) {
            CHECK(holding == binsFrom(50, 50));
        } else if (i == 69) {
            CHECK(holding == binsFrom(0, 64));
        } else {
            CHECK(holding.empty());
        }
    }

    bins.build(std::vector<GpuLight>{lightBetween(3.0f, 3.01f)}, makeCamera());
    CHECK(binsHolding(bins, 0, 1) == binsFrom(50, 50));
    bins.build({}, makeCamera());
    CHECK(bins.getMasks().empty());
}

TEST_CASE("every point a light reaches is in a bin that holds the light, and no bin past its depths does, for a moved, turned and scaled camera", "[client][lights][bins]") {
    const Mat4 turned = glm::rotate(glm::translate(Mat4(1.0f), Vec3{3.0f, -2.0f, 5.0f}), 1.1f, glm::normalize(Vec3{0.3f, 1.0f, -0.4f}));
    const std::vector<Mat4> worlds{Mat4(1.0f), turned, glm::scale(turned, Vec3{2.0f, 2.0f, 2.0f}), glm::scale(turned, Vec3{0.5f, 1.0f, 3.0f})};
    // The last pair is as close as a camera's planes can get.
    const std::vector<PacketCamera> lenses{makeCamera(1.0f, 256.0f), makeCamera(0.1f, 1000.0f), makeCamera(0.01f, 100000.0f), makeCamera(10.0f, 10.1f)};
    std::vector<GpuLight> lights;
    for (int i = 0; i < 40; i++) {
        const Vec3 unit = glm::fract(static_cast<float>(i + 1) * Vec3{0.8191725f, 0.6710436f, 0.5497005f});
        lights.push_back(makeLight(unit * 40.0f - 20.0f, 0.5f + static_cast<float>(i % 7) * 1.5f));
    }

    std::size_t reached = 0;
    for (std::size_t w = 0; w < worlds.size(); w++) {
        for (std::size_t l = 0; l < lenses.size(); l++) {
            CAPTURE(w, l);
            PacketCamera camera = lenses[l];
            camera.world = worlds[w];
            const Mat4 view = glm::inverse(camera.world);
            const TechEngine::ClipPlanes planes = camera.settings.getClipPlanes();
            LightBins bins;
            bins.build(lights, camera);

            std::size_t missing = 0;
            std::size_t tooWide = 0;
            for (std::size_t i = 0; i < lights.size(); i++) {
                const std::vector<std::uint32_t> holding = binsHolding(bins, i, lights.size());
                std::vector<bool> isHeld(LightBins::BIN_COUNT, false);
                for (const std::uint32_t bin: holding) {
                    isHeld[bin] = true;
                }
                for (int x = -5; x <= 5; x++) {
                    for (int y = -5; y <= 5; y++) {
                        for (int z = -5; z <= 5; z++) {
                            const Vec3 offset = Vec3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)} * 0.1999f;
                            if (glm::dot(offset, offset) > 0.999f) {
                                continue;
                            }
                            const float depth = -(view * Vec4(lights[i].boundsCenter + offset * lights[i].boundsRadius, 1.0f)).z;
                            if (depth < planes.nearPlane || depth > planes.farPlane) {
                                continue;
                            }
                            reached++;
                            if (!isHeld[bins.findBin(depth)]) {
                                missing++;
                            }
                        }
                    }
                }
                // The samples stop short of the sphere's edge, so its bins are held to its exact depths instead.
                const float centre = -(view * Vec4(lights[i].boundsCenter, 1.0f)).z;
                const float reach = lights[i].boundsRadius * glm::length(Vec3{view[0][2], view[1][2], view[2][2]});
                const bool isInRange = centre + reach >= planes.nearPlane && centre - reach <= planes.farPlane;
                if (!isInRange) {
                    tooWide += holding.empty() ? 0 : 1;
                } else if (!holding.empty()) {
                    // One bin of slack on each side, for rounding at a bin's edge.
                    tooWide += holding.front() + 1 < bins.findBin(std::max(centre - reach, planes.nearPlane)) ? 1 : 0;
                    tooWide += holding.back() > bins.findBin(std::min(centre + reach, planes.farPlane)) + 1 ? 1 : 0;
                }
            }
            CHECK(missing == 0);
            CHECK(tooWide == 0);
        }
    }
    CHECK(reached > 0);
}
