#pragma once

#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>

#include <edit/fields/FieldValue.hpp>

#include <cstdint>
#include <system_error>
#include <unordered_map>
#include <variant>

namespace TechEngine {
    class AssetIndex;
    class EditSession;
    class FileAccess;
    class ResourceCache;
    class Scene;
    struct AssetRow;
    struct Material;
    struct RendererSettings;
    struct Shader;
    struct Texture;

    // Edits the payloads of materials, textures and renderer settings in the cache, and only shows a shader's. Simulation
    // thread only.
    class AssetEditor {
    private:
        using EditedHandle = std::variant<ResourceHandle<Material>, ResourceHandle<Texture>, ResourceHandle<RendererSettings>, ResourceHandle<Shader>>;

        const EditSession* m_session = nullptr;
        ResourceCache* m_resources = nullptr;
        const AssetIndex* m_index = nullptr;
        FileAccess* m_files = nullptr;

        // An unsaved edit lives only in the cache, so without a handle here a scene switch would free it.
        std::unordered_map<ResourceId, EditedHandle> m_held;

    public:
        AssetEditor(const EditSession& session, ResourceCache& resources, const AssetIndex& index, FileAccess& files);

        AssetEditor(const AssetEditor&) = delete;

        AssetEditor& operator=(const AssetEditor&) = delete;

        // Holds the selected assets and the unsaved ones, loading those it did not hold, and releases every other.
        void updateHolds();

        // Before the cache shuts down, which reports what is still held as a leak.
        void releaseAll();

        void collectRow(ResourceId id, const Scene& scene, AssetRow& out) const;

        // On an error the cache still holds the payload from before the edit. changed is false when the field already holds
        // value, and oldValue is filled only when it is true.
        std::error_code setField(ResourceId id, std::uint32_t field, const FieldValue& value, bool& changed, FieldValue& oldValue);

        // Writes the held payload to the asset's indexed path. The caller clears the unsaved mark.
        std::error_code save(ResourceId id);

    private:
        bool hold(ResourceId id);

        void release(const EditedHandle& handle);

        // The part of a payload that its visit edits: a texture's sampler, so a row never copies the pixels.
        template<typename Payload>
        static auto& getFields(Payload& payload);
    };
}
