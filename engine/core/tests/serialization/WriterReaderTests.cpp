#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>
#include <TechEngine/core/serialization/Reader.hpp>
#include <TechEngine/core/serialization/Writer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using TechEngine::AssetRef;
using TechEngine::BlobHeader;
using TechEngine::BlobKind;
using TechEngine::Entity;
using TechEngine::Reader;
using TechEngine::ReadError;
using TechEngine::ResourceHandle;
using TechEngine::ResourceId;
using TechEngine::StringId;
using TechEngine::Vec3;
using TechEngine::Writer;

namespace {
    struct Pixel {
        std::uint8_t r = 0;
        std::uint8_t g = 0;
        std::uint8_t b = 0;
        std::uint8_t a = 0;

        bool operator==(const Pixel&) const = default;
    };

    struct ReferencedAsset {};

    struct WalkedSlot {
        std::string name;
        AssetRef<ReferencedAsset> asset;

        bool operator==(const WalkedSlot&) const = default;

        template<typename Archive>
        friend void visit(Archive& archive, WalkedSlot& value) {
            archive.field("name", value.name);
            archive.field("asset", value.asset);
        }
    };
}

static constexpr BlobKind TEST_KIND = {'T' | ('E' << 8) | ('S' << 16) | ('T' << 24), 3};

static constexpr BlobKind NEWER_TEST_KIND = {TEST_KIND.magic, 4};

static constexpr BlobKind OTHER_KIND = {'O' | ('T' << 8) | ('H' << 16) | ('R' << 24), 1};

static std::vector<std::byte> headerOnly(const BlobKind& kind) {
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.writeHeader(kind);
    return buffer;
}

TEST_CASE("the header round-trips through the pair", "[core][serialization]") {
    const std::vector<std::byte> buffer = headerOnly(TEST_KIND);

    REQUIRE(buffer.size() == TechEngine::BLOB_HEADER_SIZE);

    Reader reader{buffer};
    BlobHeader header;
    reader.readHeader(TEST_KIND, header);

    REQUIRE(reader.ok());
    CHECK(header.magic == TEST_KIND.magic);
    CHECK(header.formatVersion == TEST_KIND.version);
    CHECK(header.flags == 0);
    CHECK(reader.remaining() == 0);
}

TEST_CASE("the header carries its flags", "[core][serialization]") {
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.writeHeader(TEST_KIND, 0x0102);

    Reader reader{buffer};
    BlobHeader header;
    reader.readHeader(TEST_KIND, header);

    REQUIRE(reader.ok());
    CHECK(header.flags == 0x0102);
}

TEST_CASE("the header lays out the kind's magic, then its version, little-endian", "[core][serialization]") {
    const std::vector<std::byte> buffer = headerOnly(TEST_KIND);

    REQUIRE(buffer.size() == TechEngine::BLOB_HEADER_SIZE);
    CHECK(buffer[0] == std::byte{'T'});
    CHECK(buffer[1] == std::byte{'E'});
    CHECK(buffer[2] == std::byte{'S'});
    CHECK(buffer[3] == std::byte{'T'});
    CHECK(buffer[4] == std::byte{3});
    CHECK(buffer[5] == std::byte{0});
}

TEST_CASE("two kinds write different headers", "[core][serialization]") {
    CHECK(headerOnly(TEST_KIND) != headerOnly(OTHER_KIND));
    CHECK(headerOnly(TEST_KIND) != headerOnly(NEWER_TEST_KIND));
}

TEST_CASE("every primitive round-trips", "[core][serialization]") {
    std::vector<std::byte> buffer;
    Writer writer{buffer};

    writer.write(true);
    writer.write(static_cast<std::int8_t>(-8));
    writer.write(static_cast<std::uint8_t>(200));
    writer.write(static_cast<std::int16_t>(-300));
    writer.write(static_cast<std::uint16_t>(60000));
    writer.write(static_cast<std::int32_t>(-70000));
    writer.write(static_cast<std::uint32_t>(4000000000U));
    writer.write(static_cast<std::int64_t>(-5000000000LL));
    writer.write(static_cast<std::uint64_t>(18000000000000000000ULL));
    writer.write(0.5f);
    writer.write(0.25);
    writer.write(std::string_view{"TechEngine"});
    writer.write(StringId{"TechEngine.Transform"});

    Reader reader{buffer};

    bool flag = false;
    std::int8_t i8 = 0;
    std::uint8_t u8 = 0;
    std::int16_t i16 = 0;
    std::uint16_t u16 = 0;
    std::int32_t i32 = 0;
    std::uint32_t u32 = 0;
    std::int64_t i64 = 0;
    std::uint64_t u64 = 0;
    float f32 = 0.0f;
    double f64 = 0.0;
    std::string text;
    StringId id;

    reader.read(flag);
    reader.read(i8);
    reader.read(u8);
    reader.read(i16);
    reader.read(u16);
    reader.read(i32);
    reader.read(u32);
    reader.read(i64);
    reader.read(u64);
    reader.read(f32);
    reader.read(f64);
    reader.read(text);
    reader.read(id);

    REQUIRE(reader.ok());
    CHECK(flag == true);
    CHECK(i8 == -8);
    CHECK(u8 == 200);
    CHECK(i16 == -300);
    CHECK(u16 == 60000);
    CHECK(i32 == -70000);
    CHECK(u32 == 4000000000U);
    CHECK(i64 == -5000000000LL);
    CHECK(u64 == 18000000000000000000ULL);
    CHECK(f32 == 0.5f);
    CHECK(f64 == 0.25);
    CHECK(text == "TechEngine");
    CHECK(id == StringId{"TechEngine.Transform"});
    CHECK(reader.remaining() == 0);
}

TEST_CASE("a bulk span round-trips", "[core][serialization]") {
    const std::vector<Pixel> source = {Pixel{1, 2, 3, 4}, Pixel{5, 6, 7, 8}, Pixel{9, 10, 11, 12}};

    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.writeSpan(std::span<const Pixel>{source});

    Reader reader{buffer};
    std::vector<Pixel> restored;
    reader.readSpan(restored);

    REQUIRE(reader.ok());
    CHECK(restored == source);
    CHECK(reader.remaining() == 0);
}

TEST_CASE("encoding the same input twice produces identical bytes", "[core][serialization]") {
    const auto encode = [] {
        std::vector<std::byte> buffer;
        Writer writer{buffer};
        writer.writeHeader(TEST_KIND);
        writer.write(std::string_view{"deterministic"});
        writer.write(StringId{"TechEngine.Transform"});
        writer.write(1.5);
        return buffer;
    };

    CHECK(encode() == encode());
}

TEST_CASE("a truncated buffer fails soft", "[core][serialization]") {
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.write(static_cast<std::uint64_t>(42));

    buffer.resize(buffer.size() - 1);

    Reader reader{buffer};
    std::uint64_t value = 0;
    reader.read(value);

    CHECK_FALSE(reader.ok());
    CHECK(reader.error() == ReadError::Truncated);
}

TEST_CASE("a corrupted length prefix fails soft instead of over-reading", "[core][serialization]") {
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.write(std::string_view{"short"});

    buffer[0] = std::byte{0xFF};
    buffer[1] = std::byte{0xFF};

    Reader reader{buffer};
    std::string text;
    reader.read(text);

    CHECK_FALSE(reader.ok());
    CHECK(reader.error() == ReadError::Truncated);
}

TEST_CASE("the first failure is the one reported", "[core][serialization]") {
    const std::vector<std::byte> empty;
    Reader reader{empty};

    BlobHeader header;
    reader.readHeader(TEST_KIND, header);
    REQUIRE(reader.error() == ReadError::Truncated);

    std::uint32_t value = 0;
    reader.read(value);

    CHECK(reader.error() == ReadError::Truncated);
}

TEST_CASE("a wrong magic is rejected", "[core][serialization]") {
    std::vector<std::byte> buffer = headerOnly(TEST_KIND);

    buffer[0] = std::byte{0x00};

    Reader reader{buffer};
    BlobHeader header;
    reader.readHeader(TEST_KIND, header);

    CHECK_FALSE(reader.ok());
    CHECK(reader.error() == ReadError::BadMagic);
}

TEST_CASE("a wrong format version is rejected", "[core][serialization]") {
    std::vector<std::byte> buffer = headerOnly(TEST_KIND);

    buffer[4] = std::byte{0xFE};
    buffer[5] = std::byte{0xFF};

    Reader reader{buffer};
    BlobHeader header;
    reader.readHeader(TEST_KIND, header);

    CHECK_FALSE(reader.ok());
    CHECK(reader.error() == ReadError::BadVersion);
}

TEST_CASE("a blob of another kind fails with BadMagic", "[core][serialization]") {
    SECTION("an other-kind blob read as the test kind") {
        const std::vector<std::byte> buffer = headerOnly(OTHER_KIND);

        Reader reader{buffer};
        BlobHeader header;
        reader.readHeader(TEST_KIND, header);

        CHECK(reader.error() == ReadError::BadMagic);
    }

    SECTION("a test-kind blob read as the other kind") {
        const std::vector<std::byte> buffer = headerOnly(TEST_KIND);

        Reader reader{buffer};
        BlobHeader header;
        reader.readHeader(OTHER_KIND, header);

        CHECK(reader.error() == ReadError::BadMagic);
    }
}

TEST_CASE("a blob of the right kind at another version fails with BadVersion", "[core][serialization]") {
    SECTION("a newer blob read by an older reader") {
        const std::vector<std::byte> buffer = headerOnly(NEWER_TEST_KIND);

        Reader reader{buffer};
        BlobHeader header;
        reader.readHeader(TEST_KIND, header);

        CHECK(reader.error() == ReadError::BadVersion);
    }

    SECTION("an older blob read by a newer reader") {
        const std::vector<std::byte> buffer = headerOnly(TEST_KIND);

        Reader reader{buffer};
        BlobHeader header;
        reader.readHeader(NEWER_TEST_KIND, header);

        CHECK(reader.error() == ReadError::BadVersion);
    }
}

static void checkRejectedHeaderChangesNothing(const BlobKind& readAs, const ReadError expected) {
    std::vector<std::byte> buffer = headerOnly(OTHER_KIND);
    Writer writer{buffer};
    writer.write(static_cast<std::uint32_t>(42));

    Reader reader{buffer};
    BlobHeader header;
    header.magic = 0xAAAAAAAA;
    header.formatVersion = 0xBBBB;
    header.flags = 0xCCCC;
    reader.readHeader(readAs, header);

    REQUIRE(reader.error() == expected);
    CHECK(header.magic == 0xAAAAAAAA);
    CHECK(header.formatVersion == 0xBBBB);
    CHECK(header.flags == 0xCCCC);

    std::uint32_t value = 7;
    reader.read(value);

    CHECK(reader.error() == expected);
    CHECK(value == 7);
}

TEST_CASE("a rejected header leaves the output untouched and stays failed", "[core][serialization]") {
    SECTION("rejected for its magic") {
        checkRejectedHeaderChangesNothing(TEST_KIND, ReadError::BadMagic);
    }

    SECTION("rejected for its version") {
        checkRejectedHeaderChangesNothing(BlobKind{OTHER_KIND.magic, 2}, ReadError::BadVersion);
    }
}

TEST_CASE("an Entity writes its index as a u32 and reads back as Entity{index, 0}", "[core][serialization]") {
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.write(Entity{5, 3});

    std::vector<std::byte> indexOnly;
    Writer indexWriter{indexOnly};
    indexWriter.write(static_cast<std::uint32_t>(5));
    REQUIRE(buffer == indexOnly);

    Reader reader{buffer};
    Entity restored{9, 9};
    reader.read(restored);

    REQUIRE(reader.ok());
    CHECK(restored == Entity{5, 0});
    CHECK(reader.remaining() == 0);
}

TEST_CASE("an empty Entity round-trips as empty", "[core][serialization]") {
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.write(Entity{});

    Reader reader{buffer};
    Entity restored{9, 9};
    reader.read(restored);

    REQUIRE(reader.ok());
    CHECK(restored == Entity{});
    CHECK_FALSE(restored.valid());
}

TEST_CASE("a truncated Entity fails soft and leaves the output untouched", "[core][serialization]") {
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.write(Entity{5, 0});
    buffer.resize(buffer.size() - 1);

    Reader reader{buffer};
    Entity restored{9, 9};
    reader.read(restored);

    CHECK(reader.error() == ReadError::Truncated);
    CHECK(restored == Entity{9, 9});
}

TEST_CASE("an AssetRef writes only its id and reads back with an empty handle", "[core][serialization]") {
    const AssetRef<ReferencedAsset> written{ResourceId{0x1122334455667788}, ResourceHandle<ReferencedAsset>{4, 2}};
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.write(written);

    std::vector<std::byte> idOnly;
    Writer idWriter{idOnly};
    idWriter.write(static_cast<std::uint64_t>(0x1122334455667788));
    REQUIRE(buffer == idOnly);

    Reader reader{buffer};
    AssetRef<ReferencedAsset> restored{ResourceId{1}, ResourceHandle<ReferencedAsset>{7, 7}};
    reader.read(restored);

    REQUIRE(reader.ok());
    CHECK(restored.id == written.id);
    CHECK_FALSE(restored.handle.valid());
    CHECK(reader.remaining() == 0);
}

TEST_CASE("an empty AssetRef round-trips as empty", "[core][serialization]") {
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.write(AssetRef<ReferencedAsset>{});

    Reader reader{buffer};
    AssetRef<ReferencedAsset> restored{ResourceId{1}, ResourceHandle<ReferencedAsset>{7, 7}};
    reader.read(restored);

    REQUIRE(reader.ok());
    CHECK(restored == AssetRef<ReferencedAsset>{});
}

TEST_CASE("a truncated AssetRef fails soft and leaves the output untouched", "[core][serialization]") {
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.write(AssetRef<ReferencedAsset>{ResourceId{0x1122334455667788}, ResourceHandle<ReferencedAsset>{}});
    buffer.resize(buffer.size() - 1);

    Reader reader{buffer};
    const AssetRef<ReferencedAsset> original{ResourceId{1}, ResourceHandle<ReferencedAsset>{7, 7}};
    AssetRef<ReferencedAsset> restored = original;
    reader.read(restored);

    CHECK(reader.error() == ReadError::Truncated);
    CHECK(restored == original);
}

static std::vector<WalkedSlot> makeWalkedSlots() {
    return {
        WalkedSlot{"Body", AssetRef<ReferencedAsset>{ResourceId{0x000000000000B0D1}, ResourceHandle<ReferencedAsset>{4, 2}}},
        WalkedSlot{"Glass", AssetRef<ReferencedAsset>{ResourceId{0x000000000000C1A5}, ResourceHandle<ReferencedAsset>{}}},
    };
}

TEST_CASE("a vector of a visited type writes its count, then each element as its visit writes it", "[core][serialization]") {
    std::vector<WalkedSlot> source = makeWalkedSlots();
    std::vector<std::byte> buffer;
    Writer writer{buffer};

    writer.field(source);

    std::vector<std::byte> expected;
    Writer expectedWriter{expected};
    expectedWriter.write(static_cast<std::uint32_t>(2));
    expectedWriter.write(std::string_view{"Body"});
    expectedWriter.write(static_cast<std::uint64_t>(0x000000000000B0D1));
    expectedWriter.write(std::string_view{"Glass"});
    expectedWriter.write(static_cast<std::uint64_t>(0x000000000000C1A5));
    CHECK(buffer == expected);
}

TEST_CASE("a vector of a visited type round-trips element by element, and its references come back with empty handles", "[core][serialization]") {
    std::vector<WalkedSlot> source = makeWalkedSlots();
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.field(source);

    Reader reader{buffer};
    std::vector<WalkedSlot> restored;
    reader.field(restored);

    REQUIRE(reader.ok());
    REQUIRE(restored.size() == 2);
    CHECK(restored[0].name == "Body");
    CHECK(restored[0].asset.id == ResourceId{0x000000000000B0D1});
    CHECK_FALSE(restored[0].asset.handle.valid());
    CHECK(restored[1].name == "Glass");
    CHECK(restored[1].asset.id == ResourceId{0x000000000000C1A5});
    CHECK_FALSE(restored[1].asset.handle.valid());
    CHECK(reader.remaining() == 0);
}

TEST_CASE("an empty vector of a visited type writes only its count and reads back empty over a filled output", "[core][serialization]") {
    std::vector<WalkedSlot> source;
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.field(source);

    std::vector<std::byte> countOnly;
    Writer countWriter{countOnly};
    countWriter.write(static_cast<std::uint32_t>(0));
    REQUIRE(buffer == countOnly);

    Reader reader{buffer};
    std::vector<WalkedSlot> restored = makeWalkedSlots();
    reader.field(restored);

    REQUIRE(reader.ok());
    CHECK(restored.empty());
    CHECK(reader.remaining() == 0);
}

TEST_CASE("a walked vector whose count runs past its bytes fails soft instead of allocating the count", "[core][serialization]") {
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.write(static_cast<std::uint32_t>(0xFFFFFFFF));

    Reader reader{buffer};
    std::vector<WalkedSlot> restored;
    reader.field(restored);

    CHECK_FALSE(reader.ok());
    CHECK(reader.error() == ReadError::Truncated);
}

TEST_CASE("a walked vector cut inside its last element fails soft", "[core][serialization]") {
    std::vector<WalkedSlot> source = makeWalkedSlots();
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.field(source);
    buffer.resize(buffer.size() - 1);

    Reader reader{buffer};
    std::vector<WalkedSlot> restored;
    reader.field(restored);

    CHECK_FALSE(reader.ok());
    CHECK(reader.error() == ReadError::Truncated);
}

TEST_CASE("a walked vector with no room for its count fails soft and leaves the output untouched", "[core][serialization]") {
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.write(static_cast<std::uint16_t>(2));

    Reader reader{buffer};
    std::vector<WalkedSlot> restored = makeWalkedSlots();
    reader.field(restored);

    CHECK(reader.error() == ReadError::Truncated);
    CHECK(restored == makeWalkedSlots());
}

TEST_CASE("a walked vector that fails partway leaves the output untouched", "[core][serialization]") {
    std::vector<WalkedSlot> source = makeWalkedSlots();
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.field(source);
    buffer.resize(buffer.size() - 1);

    Reader reader{buffer};
    const std::vector<WalkedSlot> before{WalkedSlot{"Kept", AssetRef<ReferencedAsset>{}}};
    std::vector<WalkedSlot> restored = before;
    reader.field(restored);

    CHECK(reader.error() == ReadError::Truncated);
    CHECK(restored == before);
}

struct LabelledRecord {
    float power = 800.0f;
    Vec3 tint = Vec3(1.0f, 0.5f, 0.25f);
    std::uint32_t count = 3;

    bool operator==(const LabelledRecord&) const = default;

    template<typename Archive>
    friend void visit(Archive& archive, LabelledRecord& value) {
        archive.field("power", value.power, {.displayName = "Power", .tooltip = "Lumens.", .min = 0.0f, .max = 1000.0f, .speed = 5.0f});
        archive.field("tint", value.tint, {.color = true});
        archive.field("count", value.count, {.min = 1.0f, .max = 8.0f});
    }
};

TEST_CASE("a Vec3 writes x, y and z as three floats, the bytes of three float fields", "[core][serialization][labels]") {
    std::vector<std::byte> vectorBytes;
    Writer vectorWriter{vectorBytes};
    vectorWriter.write(Vec3(1.0f, -2.5f, 0.125f));

    std::vector<std::byte> floatBytes;
    Writer floatWriter{floatBytes};
    floatWriter.write(1.0f);
    floatWriter.write(-2.5f);
    floatWriter.write(0.125f);

    CHECK(vectorBytes.size() == 3 * sizeof(float));
    CHECK(vectorBytes == floatBytes);
}

TEST_CASE("a Vec3 round-trips", "[core][serialization][labels]") {
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.write(Vec3(1.0f, -2.5f, 0.125f));

    Reader reader{buffer};
    Vec3 restored(0.0f);
    reader.read(restored);

    REQUIRE(reader.ok());
    CHECK(restored == Vec3(1.0f, -2.5f, 0.125f));
    CHECK(reader.remaining() == 0);
}

TEST_CASE("a Vec3 cut short fails soft and leaves every axis of the output untouched", "[core][serialization][labels]") {
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.write(Vec3(1.0f, 2.0f, 3.0f));
    buffer.resize(buffer.size() - 1);

    Reader reader{buffer};
    Vec3 restored(7.0f, 8.0f, 9.0f);
    reader.read(restored);

    CHECK(reader.error() == ReadError::Truncated);
    CHECK(restored == Vec3(7.0f, 8.0f, 9.0f));
}

TEST_CASE("labels change no byte: a labelled visit writes what the same fields write without them", "[core][serialization][labels]") {
    LabelledRecord record;
    std::vector<std::byte> visited;
    Writer visitWriter{visited};
    visitWriter.field(record);

    std::vector<std::byte> handWritten;
    Writer handWriter{handWritten};
    handWriter.write(800.0f);
    handWriter.write(1.0f);
    handWriter.write(0.5f);
    handWriter.write(0.25f);
    handWriter.write(static_cast<std::uint32_t>(3));

    CHECK(visited == handWritten);
}

TEST_CASE("a labelled visit round-trips through the pair", "[core][serialization][labels]") {
    LabelledRecord saved;
    saved.power = 1700.0f;
    saved.tint = Vec3(0.25f, 0.5f, 1.0f);
    saved.count = 6;
    std::vector<std::byte> buffer;
    Writer writer{buffer};
    writer.field(saved);

    Reader reader{buffer};
    LabelledRecord restored;
    reader.field(restored);

    REQUIRE(reader.ok());
    CHECK(restored == saved);
    CHECK(reader.remaining() == 0);
}
