#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/assets/ImportBlock.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

namespace TechEngine {
    struct Texture;

    inline constexpr BlobKind MATERIAL_KIND{0x414D4554, 2};

    inline constexpr StringId MATERIAL_TYPE_TAG{"TechEngine.Material"};

    enum class MaterialSurface : std::uint8_t {
        Standard = 0,
    };

    enum class MaterialShadingModel : std::uint8_t {
        Lit = 0,
        Unlit,
    };

    // Indexed by the enum above, so reordering it moves its name.
    inline constexpr std::array<std::string_view, 2> MATERIAL_SHADING_MODEL_NAMES = {"Lit", "Unlit"};

    enum class MaterialAlphaMode : std::uint8_t {
        Opaque = 0,
        Cutout,
        Blended,
    };

    // Indexed by the enum above, so reordering it moves its name.
    inline constexpr std::array<std::string_view, 3> MATERIAL_ALPHA_MODE_NAMES = {"Opaque", "Cutout", "Blended"};

    struct Material {
        ResourceId id;
        ImportBlock importBlock;
        MaterialSurface surface = MaterialSurface::Standard;
        MaterialShadingModel shadingModel = MaterialShadingModel::Lit;
        MaterialAlphaMode alphaMode = MaterialAlphaMode::Opaque;

        float alphaCutoff = 0.5f;
        bool doubleSided = false;

        Vec4 baseColorFactor = Vec4(1.0f);
        AssetRef<Texture> baseColorTexture;

        float occlusionStrength = 1.0f;
        float roughnessFactor = 1.0f;
        float metallicFactor = 1.0f;

        // Occlusion in red, roughness in green, metallic in blue.
        AssetRef<Texture> occlusionRoughnessMetallicTexture;

        float normalScale = 1.0f;
        AssetRef<Texture> normalTexture;

        Vec3 emissiveFactor = Vec3(0.0f);
        AssetRef<Texture> emissiveTexture;

        float specular = 0.5f;

        void write(std::vector<std::byte>& out) const;

        std::error_code read(std::span<const std::byte> bytes);

        static std::error_code loadPayload(std::span<const std::byte> bytes, void* payload, std::vector<ResourceId>& dependencies);

        // Each texture that is set, in the order render reads the upload's dependency slots back.
        void collectDependencies(std::vector<ResourceId>& out) const;

        bool operator==(const Material&) const = default;

        template<typename Archive>
        friend void visit(Archive& archive, Material& value) {
            // The archives have no enum field, so each enum travels as a byte. An unknown byte reads back as the default.
            std::uint8_t shadingModel = static_cast<std::uint8_t>(value.shadingModel);
            archive.field("shadingModel", shadingModel, {.options = MATERIAL_SHADING_MODEL_NAMES});
            value.shadingModel = shadingModel < MATERIAL_SHADING_MODEL_NAMES.size() ? static_cast<MaterialShadingModel>(shadingModel) : MaterialShadingModel::Lit;
            std::uint8_t alphaMode = static_cast<std::uint8_t>(value.alphaMode);
            archive.field("alphaMode", alphaMode, {.tooltip = "Cutout drops each pixel whose opacity is under Alpha Cutoff. Blended mixes with what is behind.", .options = MATERIAL_ALPHA_MODE_NAMES});
            value.alphaMode = alphaMode < MATERIAL_ALPHA_MODE_NAMES.size() ? static_cast<MaterialAlphaMode>(alphaMode) : MaterialAlphaMode::Opaque;
            archive.field("alphaCutoff", value.alphaCutoff, {.tooltip = "Read only while Alpha Mode is Cutout.", .min = 0.0f, .max = 1.0f, .speed = 0.01f});
            archive.field("doubleSided", value.doubleSided);

            // The archives have no Vec4 field, so the factor travels as a color and an opacity.
            Vec3 baseColor = Vec3(value.baseColorFactor);
            archive.field("baseColor", baseColor, {.color = true});
            float opacity = value.baseColorFactor.a;
            archive.field("opacity", opacity, {.min = 0.0f, .max = 1.0f, .speed = 0.01f});
            value.baseColorFactor = Vec4(baseColor, opacity);
            archive.field("baseColorTexture", value.baseColorTexture);

            archive.field("occlusionStrength", value.occlusionStrength, {.min = 0.0f, .max = 1.0f, .speed = 0.01f});
            archive.field("roughnessFactor", value.roughnessFactor, {.displayName = "Roughness", .min = 0.0f, .max = 1.0f, .speed = 0.01f});
            archive.field("metallicFactor", value.metallicFactor, {.displayName = "Metallic", .min = 0.0f, .max = 1.0f, .speed = 0.01f});
            archive.field("occlusionRoughnessMetallicTexture", value.occlusionRoughnessMetallicTexture, {.displayName = "ORM Texture", .tooltip = "Occlusion in red, roughness in green, metallic in blue."});

            archive.field("normalScale", value.normalScale, {.speed = 0.01f});
            archive.field("normalTexture", value.normalTexture);

            archive.field("emissiveFactor", value.emissiveFactor, {.displayName = "Emissive", .color = true});
            archive.field("emissiveTexture", value.emissiveTexture);

            archive.field("specular", value.specular, {.min = 0.0f, .max = 1.0f, .speed = 0.01f});
        }
    };
}
