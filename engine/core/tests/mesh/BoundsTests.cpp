#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/mesh/Bounds.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/trigonometric.hpp>

#include <limits>

using Catch::Approx;
using TechEngine::Bounds;
using TechEngine::Mat4;
using TechEngine::Vec3;
using TechEngine::Vec4;

static void checkVec3(const Vec3& actual, const Vec3& expected) {
    for (int axis = 0; axis < 3; axis++) {
        CHECK(actual[axis] == Approx(expected[axis]).margin(0.0001));
    }
}

TEST_CASE("a new box is empty, and joining it changes nothing", "[core][mesh][bounds]") {
    const Bounds empty;
    CHECK(empty.isEmpty());
    CHECK_FALSE(empty.isFinite());

    // Away from the origin, so an empty box that counted as a point at 0 would show.
    const Bounds box{Vec3(5.0f, 6.0f, 7.0f), Vec3(8.0f, 9.0f, 10.0f)};
    Bounds joined = box;
    joined.extend(empty);
    CHECK(joined == box);

    joined = {};
    joined.extend(box);
    CHECK(joined == box);

    joined = {};
    joined.extend(empty);
    CHECK(joined.isEmpty());
}

TEST_CASE("a box of one point is not empty and has no size", "[core][mesh][bounds]") {
    Bounds point;
    point.extend(Vec3(-3.0f, 4.0f, -5.0f));

    CHECK_FALSE(point.isEmpty());
    CHECK(point.isFinite());
    CHECK(point.getCenter() == Vec3(-3.0f, 4.0f, -5.0f));
    CHECK(point.getRadius() == 0.0f);
}

TEST_CASE("a box grows to the points and boxes it takes, whatever their order", "[core][mesh][bounds]") {
    Bounds points;
    points.extend(Vec3(1.0f, -2.0f, 3.0f));
    points.extend(Vec3(-1.0f, 2.0f, 0.0f));
    CHECK(points == Bounds{Vec3(-1.0f, -2.0f, 0.0f), Vec3(1.0f, 2.0f, 3.0f)});

    const Bounds other{Vec3(0.0f, 0.0f, -4.0f), Vec3(6.0f, 1.0f, 1.0f)};
    Bounds first = points;
    first.extend(other);
    Bounds second = other;
    second.extend(points);
    CHECK(first == Bounds{Vec3(-1.0f, -2.0f, -4.0f), Vec3(6.0f, 2.0f, 3.0f)});
    CHECK(second == first);
}

TEST_CASE("the center and radius are those of the sphere through the corners", "[core][mesh][bounds]") {
    const Bounds box{Vec3(98.0f, 19.0f, -32.0f), Vec3(102.0f, 21.0f, -28.0f)};
    checkVec3(box.getCenter(), Vec3(100.0f, 20.0f, -30.0f));
    CHECK(box.getRadius() == Approx(3.0f));

    constexpr float largest = std::numeric_limits<float>::max();
    const Bounds huge{Vec3(-largest, 0.0f, 0.0f), Vec3(largest, 0.0f, 0.0f)};
    CHECK(huge.isFinite());
    CHECK(huge.getCenter() == Vec3(0.0f));
}

TEST_CASE("a moved box holds every moved corner and touches one on each side", "[core][mesh][bounds]") {
    const Bounds box{Vec3(1.0f, -2.0f, 3.0f), Vec3(4.0f, 5.0f, 9.0f)};
    Mat4 world(1.0f);

    SECTION("a translation") {
        world = glm::translate(Mat4(1.0f), Vec3(10.0f, -20.0f, 30.0f));
    }

    SECTION("a rotation about a slanted axis") {
        world = glm::rotate(Mat4(1.0f), glm::radians(37.0f), Vec3(1.0f, 2.0f, 3.0f));
    }

    SECTION("a mirror with an uneven scale") {
        world = glm::scale(Mat4(1.0f), Vec3(-2.0f, 0.5f, 3.0f));
    }

    SECTION("a shear, as a turned child of a stretched parent has") {
        world = glm::scale(Mat4(1.0f), Vec3(1.0f, 4.0f, 1.0f)) * glm::rotate(Mat4(1.0f), glm::radians(30.0f), Vec3(0.0f, 0.0f, 1.0f));
    }

    Bounds expected;
    for (int corner = 0; corner < 8; corner++) {
        const Vec3 local((corner & 1) != 0 ? box.max.x : box.min.x, (corner & 2) != 0 ? box.max.y : box.min.y, (corner & 4) != 0 ? box.max.z : box.min.z);
        expected.extend(Vec3(world * Vec4(local, 1.0f)));
    }
    const Bounds moved = box.transformedBy(world);
    checkVec3(moved.min, expected.min);
    checkVec3(moved.max, expected.max);
}

TEST_CASE("an empty box stays empty when it is moved", "[core][mesh][bounds]") {
    const Mat4 world = glm::translate(Mat4(1.0f), Vec3(1.0f, 2.0f, 3.0f)) * glm::scale(Mat4(1.0f), Vec3(0.0f, 1.0f, -1.0f));
    CHECK(Bounds{}.transformedBy(world) == Bounds{});
}

TEST_CASE("a box with a NaN or infinite corner is not finite", "[core][mesh][bounds]") {
    Bounds box{Vec3(0.0f), Vec3(1.0f)};
    REQUIRE(box.isFinite());

    SECTION("NaN") {
        box.min.y = std::numeric_limits<float>::quiet_NaN();
    }

    SECTION("infinity") {
        box.max.z = std::numeric_limits<float>::infinity();
    }

    CHECK_FALSE(box.isFinite());
}
