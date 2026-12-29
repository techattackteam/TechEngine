#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/core/texture/Texture.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>

#include <assets/index/AssetIndex.hpp>
#include <edit/assets/AssetEditor.hpp>
#include <edit/fields/FieldCollector.hpp>
#include <edit/fields/FieldSetter.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <project/ProjectError.hpp>

#include <algorithm>
#include <cstddef>
#include <span>
#include <system_error>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace TechEngine {
    template<typename Payload>
    auto& AssetEditor::getFields(Payload& payload) {
        if constexpr (std::is_same_v<std::remove_const_t<Payload>, Texture>) {
            return payload.sampler;
        } else {
            return payload;
        }
    }

    AssetEditor::AssetEditor(const EditSession& session, ResourceCache& resources, const AssetIndex& index, FileAccess& files) : m_session(&session), m_resources(&resources), m_index(&index), m_files(&files) {
    }

    void AssetEditor::updateHolds() {
        const std::span<const ResourceId> selected = m_session->getSelectedAssets();
        const std::unordered_set<ResourceId>& unsaved = m_session->getUnsavedAssets();

        for (auto held = m_held.begin(); held != m_held.end();) {
            const bool isSelected = std::ranges::find(selected, held->first) != selected.end();
            if (isSelected || unsaved.contains(held->first)) {
                ++held;
                continue;
            }
            release(held->second);
            held = m_held.erase(held);
        }

        bool isLoadNeeded = false;
        for (const ResourceId id: selected) {
            if (!m_held.contains(id) && hold(id)) {
                isLoadNeeded = true;
            }
        }
        if (!isLoadNeeded) {
            return;
        }

        const std::error_code loadError = m_resources->runLoadingPhase();
        if (loadError) {
            TE_LOGGER_WARN("Failed to load the selected assets: {0}", loadError.message());
        }
    }

    void AssetEditor::releaseAll() {
        for (const auto& [id, handle]: m_held) {
            release(handle);
        }
        m_held.clear();
    }

    void AssetEditor::collectRow(const ResourceId id, const Scene& scene, AssetRow& out) const {
        out = {};
        out.id = id;
        AssetRecord record;
        if (m_index->find(id, record)) {
            out.path = record.path;
            out.isEngineOwned = m_index->isEngineOwned(record.path);
        }

        const auto held = m_held.find(id);
        if (held == m_held.end()) {
            return;
        }
        std::visit(
            [this, &scene, &out](const auto handle) {
                const auto* payload = m_resources->resolve(handle);
                if (payload == nullptr) {
                    return;
                }
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(*payload)>, Shader>) {
                    for (const ShaderStageSource& stage: payload->stages) {
                        out.shaderStages.push_back({stage.stage, std::string(stage.sourcePath)});
                    }
                } else {
                    auto fields = getFields(*payload);
                    FieldCollector collector(scene, out.fields);
                    visit(collector, fields);
                }
            },
            held->second);
    }

    std::error_code AssetEditor::setField(const ResourceId id, const std::uint32_t field, const FieldValue& value, bool& changed, FieldValue& oldValue) {
        changed = false;
        const auto held = m_held.find(id);
        if (held == m_held.end()) {
            return ReadError::UnknownResource;
        }

        AssetRecord record;
        if (!m_index->find(id, record)) {
            return ReadError::UnknownResource;
        }
        if (m_index->isEngineOwned(record.path)) {
            return ProjectError::EditsEngineAsset;
        }

        return std::visit(
            [this, id, field, &value, &changed, &oldValue](const auto handle) -> std::error_code {
                const auto* payload = m_resources->resolve(handle);
                if (payload == nullptr) {
                    std::error_code payloadError;
                    if (m_resources->getError(handle, payloadError) && payloadError) {
                        return payloadError;
                    }
                    return ReadError::UnknownResource;
                }

                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(*payload)>, Shader>) {
                    return ProjectError::FieldRefused;
                } else {
                    auto fields = getFields(*payload);
                    FieldSetter setter(field, value, ResourceSlotId{});
                    visit(setter, fields);
                    if (!setter.wasApplied()) {
                        return ProjectError::FieldRefused;
                    }
                    if (!setter.changedField()) {
                        return {};
                    }
                    auto copy = *payload;
                    getFields(copy) = fields;

                    ResourceHandle<Texture> textureHandle;
                    bool holdsTexture = false;
                    const ResourceId* textureId = std::get_if<ResourceId>(&value);
                    if (textureId != nullptr && textureId->valid()) {
                        AssetRecord textureRecord;
                        if (!m_index->find(*textureId, textureRecord)) {
                            return ReadError::UnknownResource;
                        }
                        if (textureRecord.typeTag != TEXTURE_TYPE_TAG || textureRecord.side == Side::Server) {
                            return ProjectError::FieldRefused;
                        }

                        const std::error_code requestError = m_resources->request(*textureId, textureHandle);
                        if (requestError) {
                            return requestError;
                        }
                        holdsTexture = true;

                        const std::error_code loadError = m_resources->runLoadingPhase();
                        ResourceState textureState = ResourceState::Missing;
                        if (!m_resources->getState(textureHandle, textureState) || textureState != ResourceState::Ready) {
                            std::error_code textureError;
                            const bool hasTextureError = m_resources->getError(textureHandle, textureError);
                            m_resources->release(textureHandle);
                            if (hasTextureError && textureError) {
                                return textureError;
                            }
                            return ProjectError::FieldRefused;
                        }
                        if (loadError) {
                            TE_LOGGER_WARN("The texture {0} loaded, but another asset did not: {1}", textureRecord.path, loadError.message());
                        }
                    }

                    std::vector<ResourceId> dependencies;
                    constexpr bool isTexture = std::is_same_v<decltype(copy), Texture>;
                    if constexpr (!isTexture) {
                        copy.collectDependencies(dependencies);
                    }
                    const std::error_code replaceError = m_resources->replace(id, std::move(copy), dependencies, isTexture);
                    if (holdsTexture) {
                        m_resources->release(textureHandle);
                    }
                    if (replaceError) {
                        return replaceError;
                    }

                    oldValue = setter.getOldValue();
                    changed = true;
                    return {};
                }
            },
            held->second);
    }

    std::error_code AssetEditor::save(const ResourceId id) {
        const auto held = m_held.find(id);
        if (held == m_held.end()) {
            return ReadError::UnknownResource;
        }

        AssetRecord record;
        if (!m_index->find(id, record)) {
            return ReadError::UnknownResource;
        }

        return std::visit(
            [this, &record](const auto handle) -> std::error_code {
                const auto* payload = m_resources->resolve(handle);
                if (payload == nullptr) {
                    return ReadError::UnknownResource;
                }
                std::vector<std::byte> bytes;
                payload->write(bytes);
                return m_files->write(record.path, bytes);
            },
            held->second);
    }

    bool AssetEditor::hold(ResourceId id) {
        AssetRecord record;
        if (!m_index->find(id, record)) {
            return false;
        }

        EditedHandle held;
        std::error_code requestError;
        if (record.typeTag == MATERIAL_TYPE_TAG) {
            ResourceHandle<Material> handle;
            requestError = m_resources->request(id, handle);
            held = handle;
        } else if (record.typeTag == TEXTURE_TYPE_TAG) {
            ResourceHandle<Texture> handle;
            requestError = m_resources->request(id, handle);
            held = handle;
        } else if (record.typeTag == RENDERER_SETTINGS_TYPE_TAG) {
            ResourceHandle<RendererSettings> handle;
            requestError = m_resources->request(id, handle);
            held = handle;
        } else if (record.typeTag == SHADER_TYPE_TAG) {
            ResourceHandle<Shader> handle;
            requestError = m_resources->request(id, handle);
            held = handle;
        } else {
            return false;
        }

        if (requestError) {
            TE_LOGGER_WARN("Failed to request the asset {0}: {1}", record.path, requestError.message());
            return false;
        }
        m_held.emplace(id, held);
        return true;
    }

    void AssetEditor::release(const EditedHandle& handle) {
        std::visit(
            [this](const auto& h) {
                m_resources->release(h);
            },
            handle);
    }
}
