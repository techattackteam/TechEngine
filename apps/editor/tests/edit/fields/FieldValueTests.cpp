#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <edit/fields/FieldValue.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>
#include <string>

using TechEngine::describeFieldValue;
using TechEngine::FieldValue;

TEST_CASE("a one-byte integer is described as a number, never as a character", "[editor][edit]") {
    CHECK(describeFieldValue(FieldValue{std::int8_t{65}}) == "65");
    CHECK(describeFieldValue(FieldValue{std::int8_t{-8}}) == "-8");
    CHECK(describeFieldValue(FieldValue{std::uint8_t{255}}) == "255");
}

TEST_CASE("a string is described in quotes, and an empty one as two quotes", "[editor][edit]") {
    CHECK(describeFieldValue(FieldValue{std::string("Crate")}) == "\"Crate\"");
    CHECK(describeFieldValue(FieldValue{std::string()}) == "\"\"");
}

TEST_CASE("bools and the widest integers are described in full", "[editor][edit]") {
    CHECK(describeFieldValue(FieldValue{true}) == "true");
    CHECK(describeFieldValue(FieldValue{false}) == "false");
    CHECK(describeFieldValue(FieldValue{std::numeric_limits<std::uint64_t>::max()}) == "18446744073709551615");
    CHECK(describeFieldValue(FieldValue{std::numeric_limits<std::int64_t>::min()}) == "-9223372036854775808");
}

TEST_CASE("an asset id is described as the logs print one, in 16 hex digits", "[editor][edit]") {
    CHECK(describeFieldValue(FieldValue{TechEngine::ResourceId{0xA55E7}}) == "0x00000000000a55e7");
    CHECK(describeFieldValue(FieldValue{TechEngine::ResourceId{}}) == "0x0000000000000000");
}

TEST_CASE("an entity is described as the logs print one, its index and generation", "[editor][edit]") {
    CHECK(describeFieldValue(FieldValue{TechEngine::Entity{4, 2}}) == "4:2");
}

TEST_CASE("a Vec3 is described as its three axes in brackets", "[editor][edit]") {
    CHECK(describeFieldValue(FieldValue{TechEngine::Vec3(1.0f, 0.5f, 0.25f)}) == "(1, 0.5, 0.25)");
}
