#pragma once

#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/texture/Texture.hpp>

#include <assets/import/ImageDecoder.hpp>
#include <assets/import/ImportProgress.hpp>
#include <assets/index/AssetIndex.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace TechEngine {
    class FileAccess;

    enum class TexturePurpose : std::uint8_t {
        BaseColor,
        OcclusionRoughnessMetallic,
        Normal,
        Emissive,
    };

    struct SkyImportRequest {
        std::string sourcePath;
        // The texture's file name beside the source, without its extension. Empty takes the source file's name.
        std::string name;
    };

    struct SkyImportResult {
        // The texture alone.
        std::vector<AssetRecord> records;
    };

    class TextureImporter {
    private:
        FileAccess* m_files = nullptr;
        std::function<ResourceId()> m_generateId;

    public:
        // The largest value each RGB9E5 channel keeps: (511 / 512) * 2^16.
        static constexpr float RGB9E5_MAX_VALUE = 65408.0f;

        // Only importSky needs an instance. generateId must return a new id on every call.
        TextureImporter(FileAccess& files, std::function<ResourceId()> generateId);

        static TextureFormat formatOf(TexturePurpose purpose);

        static std::string_view purposeName(TexturePurpose purpose);

        // "repeat-linear", or with two wraps "repeat-clamp-linear", U first.
        static std::string samplerName(const TextureSampler& sampler);

        // "<image>#<purpose>#<sampler>", the name in a texture's source key. An ORM with a roughness bake adds
        // "#<normal image>#<roughness factor>#<normal scale>" to it.
        static std::string keyName(std::string_view imageName, TexturePurpose purpose, const TextureSampler& sampler);

        // Red from occlusion, green times roughnessFactor and blue from metallicRoughness, and alpha 255. Both are scaled
        // bilinearly to the largest width and height of the three images, and an image with a side of 0 gives its channels
        // 255. normalMap gives only its size, so that every mip of the result has a mip of the normal map to match.
        static void packOcclusionRoughnessMetallic(const ByteImage& occlusion, const ByteImage& metallicRoughness, const ByteImage& normalMap, float roughnessFactor, ByteImage& out);

        // Fills the format, the size and the full mip chain from 8-bit RGBA, and leaves the rest of out alone. Base color
        // and emissive are sRGB and filtered in linear light; a normal map's xyz is renormalized at every level.
        static void encode(const ByteImage& image, TexturePurpose purpose, Texture& out);

        // As encode, for a packed ORM drawn with normalMap: every mip below the top is rougher by the bumps it averages
        // away. A normal map with a side of 0 adds nothing.
        static void encodeWithNormalMap(const ByteImage& packed, const ByteImage& normalMap, float normalScale, Texture& out);

        // Raises the green of each level of packedChain by the spread of the normals under each of its texels. normals is
        // the normal map at the size of the chain's source, with xyz in -1 to 1 and not yet scaled or normalized.
        static void addLostNormalVariation(const FloatImage& normals, float normalScale, std::vector<FloatImage>& packedChain);

        // Every level after the source down to 1x1, largest first. The source is not copied into the list, so the chain
        // has Texture::mipCount - 1 entries. A source with a side of 0 gives none.
        static void buildMipChain(const FloatImage& source, std::vector<FloatImage>& out);

        // As buildMipChain, for unit normals in xyz: each level's xyz is normalized again before the next level is made
        // from it. A texel whose xyz averages to zero becomes (0, 0, 1). Alpha is filtered as in buildMipChain.
        static void buildNormalMapMipChain(const FloatImage& source, std::vector<FloatImage>& out);

        // Each side is halved, and a side of 1 stays 1. An output pixel is the mean of the 2x2 pixels at twice its
        // position, and a tap past the edge repeats the last pixel, so an odd side loses its last row or column.
        static void downsample(const FloatImage& above, FloatImage& out);

        // Negative and NaN channels become 0, and a channel above RGB9E5_MAX_VALUE becomes RGB9E5_MAX_VALUE. The result is
        // red in bits 0-8, green in 9-17, blue in 18-26 and the biased exponent in 27-31, as GL_RGB9_E5 stores it.
        static std::uint32_t packRgb9E5(float red, float green, float blue);

        static void unpackRgb9E5(std::uint32_t packed, float& red, float& green, float& blue);

        // The texture beside the source named name, or the source's own name when name is empty. A suffix of 0 adds
        // nothing, and 1 turns Sky.hdr into Sky_1.tetexture.
        static std::string skyOutputPath(std::string_view sourcePath, std::string_view name, std::uint32_t suffix);

        // A Radiance .hdr becomes an RGB9E5 texture beside it, at the first skyOutputPath whose name is free. Writes
        // nothing when it fails, and two imports at once never share a file. Reports the SKY_*_STEP steps to progress.
        std::error_code importSky(const SkyImportRequest& request, SkyImportResult& out, const ImportProgress& progress = {}) const;

        static bool isHdr(std::string_view sourcePath);

    private:
        std::error_code createSkyFile(const SkyImportRequest& request, std::span<const std::byte> bytes, std::string& out) const;

        static void toFloat(const ByteImage& image, TexturePurpose purpose, FloatImage& out);

        static void toBytes(const FloatImage& image, TexturePurpose purpose, ByteImage& out);

        static void scaleBilinear(const ByteImage& image, std::uint32_t width, std::uint32_t height, ByteImage& out);

        static void encodeLevels(const ByteImage& image, const std::vector<FloatImage>& chain, TexturePurpose purpose, Texture& out);

        static void encodeLevel(const ByteImage& level, TexturePurpose purpose, std::vector<std::byte>& out);

        static void buildChain(const FloatImage& source, bool renormalizeLevels, std::vector<FloatImage>& out);

        static void renormalize(FloatImage& image);

        static float clampRgb9E5Channel(float value);

        static void packRgb9E5Level(const FloatImage& image, std::vector<std::byte>& out);

        static float srgbToLinear(float value);

        static float linearToSrgb(float value);

        static std::uint8_t toByte(float value);

        static std::string_view wrapName(TextureWrap wrap);
    };
}
