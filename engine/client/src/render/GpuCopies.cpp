#include <TechEngine/base/diagnostics/Assert.hpp>
#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/core/texture/Texture.hpp>

#include <render/GpuCopies.hpp>
#include <render/device/IRenderDevice.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <set>
#include <utility>

namespace TechEngine {
    std::error_code GpuCopies::initialize(IRenderDevice& device) {
        m_device = &device;
        const std::error_code geometryError = m_geometry.initialize(device);
        if (geometryError) {
            return geometryError;
        }
        return m_materials.initialize(device);
    }

    void GpuCopies::apply(const std::span<const ResourceUploadRecord> records, const std::uint64_t frame, std::vector<FinishedUpload>& finished) {
        for (const ResourceUploadRecord& record: records) {
            if (record.kind == ResourceUploadKind::Upload) {
                GpuCopy copy;
                copy.typeTag = record.typeTag;
                copy.id = record.id;
                copy.dependencies = record.dependencies;
                const std::error_code uploadError = upload(record, copy);
                if (uploadError) {
                    TE_LOGGER_ERROR("GpuCopies: {0} {1:#018x} was not uploaded: {2}", record.typeTag, record.id.value(), uploadError.message());
                }
                // Only after the handler: a material reload reads the copy it replaces to keep its record.
                const auto existing = m_copies.find(record.slot);
                if (existing == m_copies.end()) {
                    m_copies.emplace(record.slot, std::move(copy));
                } else if (uploadError) {
                    existing->second.isStale = true;
                } else {
                    GpuCopy replaced = std::exchange(existing->second, std::move(copy));
                    if (replaced.typeTag == MATERIAL_TYPE_TAG) {
                        replaced.materialRecord = DEFAULT_MATERIAL_RECORD;
                    }
                    // An upload with the same pixels keeps the texture, and dropping the old copy would destroy it.
                    if (replaced.texture == existing->second.texture) {
                        replaced.texture = {};
                    }
                    retire(std::move(replaced), frame);
                }
                finished.push_back(FinishedUpload{record.slot, record.token});
            } else if (record.kind == ResourceUploadKind::Release) {
                auto it = m_copies.find(record.slot);
                if (it != m_copies.end()) {
                    it->second.released = true;
                } else {
                    TE_LOGGER_WARN("GpuCopies: release for unknown slot {0}", record.slot.index);
                }
            }
        }
    }

    void GpuCopies::retireUnreachable(const std::span<const FramePacket* const> packets, const std::uint64_t frame) {
        if (!std::ranges::any_of(m_copies, [](const auto& entry) {
                return entry.second.released;
            })) {
            return;
        }

        std::set<ResourceSlotId> reachableSlots;
        std::vector<ResourceSlotId> pendingSlots;
        const auto markReachable = [&reachableSlots, &pendingSlots](const ResourceSlotId slot) {
            if (reachableSlots.insert(slot).second) {
                pendingSlots.push_back(slot);
            }
        };

        for (const FramePacket* packet: packets) {
            if (packet == nullptr) {
                continue;
            }
            for (const PacketInstance& instance: packet->instances) {
                markReachable(instance.mesh.slot());

                const std::size_t firstMaterial = instance.firstMaterial;
                if (firstMaterial >= packet->materials.size()) {
                    continue;
                }
                const std::size_t materialCount = std::min(static_cast<std::size_t>(instance.materialCount), packet->materials.size() - firstMaterial);
                for (std::size_t materialIndex = 0; materialIndex < materialCount; materialIndex++) {
                    markReachable(packet->materials[firstMaterial + materialIndex].slot());
                }
            }
        }

        for (const auto& [slot, copy]: m_copies) {
            if (!copy.released) {
                markReachable(slot);
            }
        }

        while (!pendingSlots.empty()) {
            const ResourceSlotId slot = pendingSlots.back();
            pendingSlots.pop_back();
            const GpuCopy* copy = findCopy(slot);
            if (copy == nullptr) {
                continue;
            }
            for (const ResourceSlotId dependency: copy->dependencies) {
                markReachable(dependency);
            }
        }

        auto it = m_copies.begin();
        while (it != m_copies.end()) {
            if (it->second.released && !reachableSlots.contains(it->first)) {
                retire(std::move(it->second), frame);
                it = m_copies.erase(it);
            } else {
                it++;
            }
        }
    }

    void GpuCopies::dropFinished(const std::uint64_t completedFrame) {
        auto it = m_retired.begin();
        while (it != m_retired.end()) {
            if (it->lastFrame <= completedFrame) {
                dropCopy(it->copy);
                it = m_retired.erase(it);
            } else {
                it++;
            }
        }
    }

    std::size_t GpuCopies::getRetiredCount() const {
        return m_retired.size();
    }

    void GpuCopies::retire(GpuCopy copy, const std::uint64_t frame) {
        TE_CHECK(frame > 0, "GpuCopies::retire called at frame 0 for copy {0:#018x}; frames are numbered from 1", copy.id.value());
        const std::uint64_t lastFrame = frame > 0 ? frame - 1 : 0;
        m_retired.push_back(RetiredGpuCopy{std::move(copy), lastFrame});
    }

    void GpuCopies::dropCopy(GpuCopy& copy) {
        m_geometry.free(copy.geometry);
        copy.geometry = {};
        if (copy.materialRecord != DEFAULT_MATERIAL_RECORD) {
            m_materials.free(copy.materialRecord);
            copy.materialRecord = DEFAULT_MATERIAL_RECORD;
        }
        destroyTexture(copy);
    }

    void GpuCopies::destroyTexture(GpuCopy& copy) {
        if (copy.texture.valid()) {
            m_device->destroyTexture(copy.texture);
            copy.texture = {};
        }
    }

    const GpuCopy* GpuCopies::findCopy(const ResourceSlotId slot) const {
        const auto it = m_copies.find(slot);
        if (it == m_copies.end()) {
            return nullptr;
        }
        return &it->second;
    }

    const GeometryBuffers& GpuCopies::getGeometry() const {
        return m_geometry;
    }

    const MaterialBuffer& GpuCopies::getMaterials() const {
        return m_materials;
    }

    const GpuCopy* GpuCopies::findRendererSettings() const {
        const auto it = std::ranges::find_if(m_copies, [](const auto& entry) {
            return entry.second.typeTag == RENDERER_SETTINGS_TYPE_TAG && !entry.second.released;
        });
        if (it == m_copies.end()) {
            return nullptr;
        }
        return &it->second;
    }

    std::uint64_t GpuCopies::getShaderGeneration() const {
        return m_shaderGeneration;
    }

    std::uint64_t GpuCopies::getDrawGeneration() const {
        return m_drawGeneration;
    }

    void GpuCopies::shutdown() {
        for (auto& [slot, copy]: m_copies) {
            destroyTexture(copy);
        }
        for (RetiredGpuCopy& retired: m_retired) {
            destroyTexture(retired.copy);
        }
        m_materials.shutdown();
        m_geometry.shutdown();
        m_copies.clear();
        m_retired.clear();
    }

    std::error_code GpuCopies::upload(const ResourceUploadRecord& record, GpuCopy& copy) {
        if (record.typeTag == MESH_TYPE_TAG) {
            return uploadMesh(record, copy);
        }
        if (record.typeTag == TEXTURE_TYPE_TAG) {
            return uploadTexture(record, copy);
        }
        if (record.typeTag == MATERIAL_TYPE_TAG) {
            return uploadMaterial(record, copy);
        }
        if (record.typeTag == SHADER_TYPE_TAG) {
            return uploadShader(record, copy);
        }
        if (record.typeTag == RENDERER_SETTINGS_TYPE_TAG) {
            return uploadRendererSettings(record, copy);
        }
        TE_LOGGER_WARN("GpuCopies: no upload handler for {0}", record.typeTag);
        return {};
    }

    std::error_code GpuCopies::uploadMesh(const ResourceUploadRecord& record, GpuCopy& copy) {
        const Mesh& mesh = *static_cast<const Mesh*>(record.payload);
        resolveMeshSlots(mesh, record.dependencies, copy.meshSlots);
        m_drawGeneration++;
        return m_geometry.place(mesh, copy.geometry);
    }

    std::error_code GpuCopies::uploadTexture(const ResourceUploadRecord& record, GpuCopy& copy) {
        const Texture& texture = *static_cast<const Texture*>(record.payload);
        const std::string debugName = std::format("Texture {0:#018x}", record.id.value());
        TextureDescription description = describeTexture(texture);
        description.debugName = debugName;

        const GpuCopy* previous = findCopy(record.slot);
        if (record.isSamePixels && previous != nullptr && previous->texture.valid() && !previous->isStale) {
            copy.texture = previous->texture;
            m_device->setTextureSampler(copy.texture, description.sampler);
        } else {
            const std::error_code createError = m_device->createTexture(description, copy.texture);
            if (createError) {
                return createError;
            }
            for (std::size_t level = 0; level < texture.mips.size(); level++) {
                m_device->updateTexture(copy.texture, static_cast<std::uint32_t>(level), texture.mips[level]);
            }
            m_device->makeTextureResident(copy.texture);
        }
        copy.textureHeight = texture.height;
        refreshMaterialsNaming(record.slot, m_device->getBindlessHandle(copy.texture));
        return {};
    }

    std::error_code GpuCopies::uploadMaterial(const ResourceUploadRecord& record, GpuCopy& copy) {
        const Material& material = *static_cast<const Material*>(record.payload);
        GpuMaterial gpuMaterial;
        gpuMaterial.albedo = material.baseColorFactor;
        gpuMaterial.emissiveFactor = material.emissiveFactor;
        gpuMaterial.alphaCutoff = material.alphaCutoff;
        gpuMaterial.occlusionStrength = material.occlusionStrength;
        gpuMaterial.roughnessFactor = material.roughnessFactor;
        gpuMaterial.metallicFactor = material.metallicFactor;
        gpuMaterial.normalScale = material.normalScale;
        gpuMaterial.shadingModel = static_cast<std::uint32_t>(material.shadingModel);
        gpuMaterial.specular = material.specular;

        copy.alphaMode = material.alphaMode;
        copy.doubleSided = material.doubleSided;
        m_drawGeneration++;
        resolveTextureSlots(material, record.dependencies, copy.textureSlots);
        for (std::size_t input = 0; input < MATERIAL_TEXTURE_INPUT_COUNT; input++) {
            const GpuCopy* textureCopy = findCopy(copy.textureSlots[input]);
            if (textureCopy != nullptr && textureCopy->texture.valid()) {
                gpuMaterial.setTextureHandle(input, m_device->getBindlessHandle(textureCopy->texture));
            }
        }

        const GpuCopy* previous = findCopy(record.slot);
        const bool reload = previous != nullptr && previous->materialRecord != DEFAULT_MATERIAL_RECORD;
        copy.materialRecord = reload ? previous->materialRecord : m_materials.allocate();
        const std::error_code writeError = m_materials.write(copy.materialRecord, gpuMaterial);
        if (writeError && !reload) {
            m_materials.free(copy.materialRecord);
            copy.materialRecord = DEFAULT_MATERIAL_RECORD;
        }
        return writeError;
    }

    std::error_code GpuCopies::uploadShader(const ResourceUploadRecord& record, GpuCopy& copy) {
        const Shader& shader = *static_cast<const Shader*>(record.payload);
        const ShaderStageSource* vertex = shader.findStage(ShaderStage::Vertex);
        const ShaderStageSource* fragment = shader.findStage(ShaderStage::Fragment);
        const ShaderStageSource* compute = shader.findStage(ShaderStage::Compute);
        copy.vertexShaderSource = vertex != nullptr ? vertex->source : std::string();
        copy.fragmentShaderSource = fragment != nullptr ? fragment->source : std::string();
        copy.computeShaderSource = compute != nullptr ? compute->source : std::string();
        m_shaderGeneration++;
        return {};
    }

    std::error_code GpuCopies::uploadRendererSettings(const ResourceUploadRecord& record, GpuCopy& copy) {
        const RendererSettings& settings = *static_cast<const RendererSettings*>(record.payload);
        copy.tonemap = settings.tonemap;
        copy.antiAliasing = settings.antiAliasing;
        std::size_t dependency = 0;
        const auto takeSlot = [&](const AssetRef<Shader>& shader, ResourceSlotId& out) {
            if (shader.id == ResourceId{}) {
                return;
            }
            const bool dependencyAvailable = dependency < record.dependencies.size();
            TE_CHECK(dependencyAvailable, "GpuCopies: renderer settings name more shaders than the upload has dependency slots");
            if (dependencyAvailable) {
                out = record.dependencies[dependency];
            }
            dependency++;
        };
        takeSlot(settings.forwardShader, copy.forwardShader);
        takeSlot(settings.shapeShader, copy.shapeShader);
        takeSlot(settings.gridShader, copy.gridShader);
        takeSlot(settings.finalShader, copy.finalShader);
        takeSlot(settings.dfgShader, copy.dfgShader);
        takeSlot(settings.skyShader, copy.skyShader);
        takeSlot(settings.skyCubeShader, copy.skyCubeShader);
        takeSlot(settings.skyPrefilterShader, copy.skyPrefilterShader);
        takeSlot(settings.skyShShader, copy.skyShShader);
        takeSlot(settings.lightTilesShader, copy.lightTilesShader);
        takeSlot(settings.instanceWorldsShader, copy.instanceWorldsShader);
        const GpuCopy* storedCopy = findCopy(record.slot);
        if (storedCopy == nullptr || storedCopy->forwardShader != copy.forwardShader || storedCopy->shapeShader != copy.shapeShader || storedCopy->gridShader != copy.gridShader || storedCopy->finalShader != copy.finalShader || storedCopy->dfgShader != copy.dfgShader ||
            storedCopy->skyShader != copy.skyShader || storedCopy->skyCubeShader != copy.skyCubeShader || storedCopy->skyPrefilterShader != copy.skyPrefilterShader || storedCopy->skyShShader != copy.skyShShader || storedCopy->lightTilesShader != copy.lightTilesShader ||
            storedCopy->instanceWorldsShader != copy.instanceWorldsShader) {
            m_shaderGeneration++;
        }
        return {};
    }

    void GpuCopies::refreshMaterialsNaming(const ResourceSlotId texture, const std::uint64_t bindlessHandle) {
        // This scans every copy on each texture upload. If it shows up in a profile, keep a map from each texture slot to the material copies that name it.
        for (const auto& [slot, copy]: m_copies) {
            if (copy.typeTag != MATERIAL_TYPE_TAG || copy.materialRecord == DEFAULT_MATERIAL_RECORD) {
                continue;
            }
            GpuMaterial record = m_materials.getRecord(copy.materialRecord);
            bool namesTexture = false;
            for (std::size_t input = 0; input < MATERIAL_TEXTURE_INPUT_COUNT; input++) {
                if (copy.textureSlots[input] == texture) {
                    record.setTextureHandle(input, bindlessHandle);
                    namesTexture = true;
                }
            }
            if (namesTexture) {
                const std::error_code writeError = m_materials.write(copy.materialRecord, record);
                if (writeError) {
                    TE_LOGGER_ERROR("GpuCopies: material {0:#018x} was not updated with the handle of texture slot {1}: {2}", copy.id.value(), texture.index, writeError.message());
                }
            }
        }
    }

    void GpuCopies::resolveMeshSlots(const Mesh& mesh, const std::vector<ResourceSlotId>& dependencies, std::vector<GpuMeshSlot>& out) {
        out.clear();
        std::size_t dependencyIndex = 0;
        for (const MeshSlot& meshSlot: mesh.slots) {
            GpuMeshSlot gpuSlot;
            gpuSlot.firstIndex = meshSlot.firstIndex;
            gpuSlot.indexCount = meshSlot.indexCount;
            if (meshSlot.defaultMaterial.valid()) {
                const bool dependencyAvailable = dependencyIndex < dependencies.size();
                TE_CHECK(dependencyAvailable, "GpuCopies: mesh slot default material dependency list is incomplete");
                if (dependencyAvailable) {
                    gpuSlot.defaultMaterial = dependencies[dependencyIndex];
                    dependencyIndex++;
                }
            }
            out.push_back(gpuSlot);
        }
    }

    void GpuCopies::resolveTextureSlots(const Material& material, const std::vector<ResourceSlotId>& dependencies, std::array<ResourceSlotId, MATERIAL_TEXTURE_INPUT_COUNT>& out) {
        out = {};
        std::size_t dependencyIndex = 0;
        const auto assignTextureSlot = [&](const ResourceId texture, const std::size_t input) {
            if (texture == ResourceId{}) {
                return;
            }
            const bool dependencyAvailable = dependencyIndex < dependencies.size();
            TE_CHECK(dependencyAvailable, "GpuCopies: material texture dependency list is incomplete");
            if (dependencyAvailable) {
                out[input] = dependencies[dependencyIndex];
                dependencyIndex++;
            }
        };

        constexpr std::size_t BASE_COLOR_INPUT = 0;
        constexpr std::size_t PACKED_ORM_INPUT = 1;
        constexpr std::size_t NORMAL_INPUT = 2;
        constexpr std::size_t EMISSIVE_INPUT = 3;

        assignTextureSlot(material.baseColorTexture.id, BASE_COLOR_INPUT);
        assignTextureSlot(material.occlusionRoughnessMetallicTexture.id, PACKED_ORM_INPUT);
        assignTextureSlot(material.normalTexture.id, NORMAL_INPUT);
        assignTextureSlot(material.emissiveTexture.id, EMISSIVE_INPUT);
    }

    TextureDescription GpuCopies::describeTexture(const Texture& texture) {
        TextureDescription description;
        description.width = static_cast<int>(texture.width);
        description.height = static_cast<int>(texture.height);
        description.mipLevels = static_cast<int>(texture.mips.size());
        switch (texture.format) {
            case TextureFormat::Bc7Srgb:
                description.format = GpuTextureFormat::Bc7Srgb;
                break;
            case TextureFormat::Bc7Unorm:
                description.format = GpuTextureFormat::Bc7Unorm;
                break;
            case TextureFormat::Bc5Unorm:
                description.format = GpuTextureFormat::Bc5Unorm;
                break;
            case TextureFormat::Rgb9E5:
                description.format = GpuTextureFormat::Rgb9E5;
                break;
        }
        description.sampler.wrapU = getGpuWrap(texture.sampler.wrapU);
        description.sampler.wrapV = getGpuWrap(texture.sampler.wrapV);
        description.sampler.filter = texture.sampler.filter == TextureFilter::Nearest ? GpuTextureFilter::Nearest : GpuTextureFilter::Linear;
        return description;
    }

    GpuTextureWrap GpuCopies::getGpuWrap(const TextureWrap wrap) {
        switch (wrap) {
            case TextureWrap::Repeat:
                return GpuTextureWrap::Repeat;
            case TextureWrap::Clamp:
                return GpuTextureWrap::Clamp;
            case TextureWrap::Mirror:
                return GpuTextureWrap::Mirror;
        }
        return GpuTextureWrap::Repeat;
    }
}
