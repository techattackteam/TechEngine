#include <TechEngine/base/diagnostics/Assert.hpp>
#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/SimulationContext.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/BootRecord.hpp>
#include <TechEngine/core/resources/PackWriter.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/platform/files/FileError.hpp>
#include <TechEngine/platform/files/MountTable.hpp>

#include <assets/index/AssetIndex.hpp>
#include <project/Project.hpp>

#include <toml++/toml.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

namespace TechEngine {
    struct ExportTargetSides {
        Role role{};
        bool shipsClient = false;
        bool shipsServer = false;
        std::span<const std::string_view> settingsSystems;

        bool ships(const Side side) const {
            return side == Side::Common || (side == Side::Client && shipsClient) || (side == Side::Server && shipsServer);
        }
    };

    struct ExportPackFile {
        Side side = Side::Common;
        const char* name = nullptr;
    };

    struct ExportPack {
        ExportPackFile file;
        PackWriter writer;
    };

    struct ExportReference {
        ResourceId holder;
        ResourceId id;
    };

    static constexpr std::array<std::string_view, 1> CLIENT_SETTINGS_SYSTEMS{RENDERER_SETTINGS_SYSTEM};

    static constexpr std::array<ExportTargetSides, 1> EXPORT_TARGETS{{
        {Role::Client, true, false, CLIENT_SETTINGS_SYSTEMS},
        // TODO: add the server targets when a server executable or hosting exists.
        // {Role::DedicatedServer, false, true},
        // {Role::ListenServer, true, true},
    }};

    static constexpr std::array<ExportPackFile, 3> PACK_FILES{{
        {Side::Common, "common.tepack"},
        {Side::Client, "client.tepack"},
        {Side::Server, "server.tepack"},
    }};

    std::error_code Project::load(const FileAccess& files, std::string_view manifestPath) {
        std::vector<std::byte> bytes;
        const std::error_code readError = files.read(manifestPath, bytes);
        if (readError) {
            return readError;
        }

        const std::string_view text = bytes.empty() ? std::string_view{} : std::string_view{reinterpret_cast<const char*>(bytes.data()), bytes.size()};

        const toml::parse_result parsed = toml::parse(text);
        if (!parsed) {
            return ProjectError::ParseFailed;
        }

        const std::optional<std::string> name = parsed["name"].value<std::string>();
        if (!name) {
            return ProjectError::SchemaInvalid;
        }

        std::filesystem::path physical;
        const std::error_code resolveError = files.resolve(manifestPath, physical);
        if (resolveError) {
            return resolveError;
        }

        const auto sceneNode = parsed["export"]["client"]["startupScene"];
        ResourceId clientStartupScene;
        if (sceneNode) {
            const std::optional<std::string> sceneID = sceneNode.value_exact<std::string>();
            if (!sceneID || !parseResourceId(*sceneID, clientStartupScene)) {
                return ProjectError::SchemaInvalid;
            }
        }

        std::vector<SystemSettingsEntry> systemSettings;
        const auto settingsNode = parsed["settings"];
        if (settingsNode) {
            const toml::table* settingsTable = settingsNode.as_table();
            if (settingsTable == nullptr) {
                return ProjectError::SchemaInvalid;
            }
            for (const auto& [key, node]: *settingsTable) {
                const std::optional<std::string> idText = node.value_exact<std::string>();
                ResourceId id;
                if (!idText || !parseResourceId(*idText, id)) {
                    return ProjectError::SchemaInvalid;
                }
                systemSettings.push_back(SystemSettingsEntry{std::string(key.str()), id});
            }
        }

        m_root = physical.parent_path();
        m_name = *name;
        m_clientStartupScene = clientStartupScene;
        m_systemSettings = std::move(systemSettings);
        return {};
    }

    std::error_code Project::save(FileAccess& files, const std::string_view manifestPath) const {
        toml::table manifest;
        manifest.insert_or_assign("name", m_name);
        if (m_clientStartupScene.valid()) {
            toml::table client;
            client.insert_or_assign("startupScene", std::format("{:#018x}", m_clientStartupScene.value()));
            toml::table exportTargets;
            exportTargets.insert_or_assign("client", std::move(client));
            manifest.insert_or_assign("export", std::move(exportTargets));
        }

        if (!m_systemSettings.empty()) {
            toml::table settings;
            for (const SystemSettingsEntry& entry: m_systemSettings) {
                settings.insert_or_assign(entry.system, std::format("{:#018x}", entry.settings.value()));
            }
            manifest.insert_or_assign("settings", std::move(settings));
        }

        std::ostringstream stream;
        stream << manifest;
        const std::string text = stream.str();

        const std::span bytes{reinterpret_cast<const std::byte*>(text.data()), text.size()};

        const std::error_code writeError = files.write(manifestPath, bytes);
        if (writeError) {
            return writeError;
        }
        return {};
    }

    std::error_code Project::exportTo(const Role target, const AssetIndex& index, const FileAccess& files, ComponentRegistry& registry, const ResourceCache& resources, const std::filesystem::path& runtimePath, const std::filesystem::path& exportFolder) const {
        const auto exportTarget = std::ranges::find(EXPORT_TARGETS, target, &ExportTargetSides::role);
        TE_CHECK(exportTarget != EXPORT_TARGETS.end(), "Export target {0} is not built yet", static_cast<int>(target));

        const ResourceId startupScene = getExportStartupScene(target);
        if (!startupScene.valid()) {
            return ProjectError::NoStartupScene;
        }

        AssetRecord scene;
        if (!index.find(startupScene, scene)) {
            return ProjectError::UnknownStartupScene;
        }
        if (!exportTarget->ships(scene.side)) {
            return ProjectError::StartupSceneNotInTarget;
        }

        std::vector<SystemSettingsEntry> systemSettings;
        const std::error_code settingsError = collectSystemSettings(*exportTarget, index, systemSettings);
        if (settingsError) {
            return settingsError;
        }

        std::vector<std::byte> scenePayload;
        const std::error_code readError = files.read(scene.path, scenePayload);
        if (readError) {
            return readError;
        }

        std::vector<AssetRecord> reached;
        std::vector<std::vector<std::byte>> payloads;
        const std::error_code reachError = collectReachedAssets(scene, scenePayload, systemSettings, index, files, registry, resources, reached, payloads);
        if (reachError) {
            return reachError;
        }
        payloads[0] = std::move(scenePayload);

        std::vector<ExportPack> packs;
        RolePacks rolePacks;
        rolePacks.role = target;
        for (const ExportPackFile& file: PACK_FILES) {
            if (exportTarget->ships(file.side)) {
                packs.emplace_back().file = file;
                rolePacks.packs.emplace_back(file.name);
            }
        }

        BootRecord bootRecord;
        bootRecord.startupScene = scene.id;
        bootRecord.systemSettings = std::move(systemSettings);
        bootRecord.rolePacks = {rolePacks};
        for (const AssetRecord& record: reached) {
            bootRecord.sides.push_back({record.id, record.side});
        }
        std::vector<std::byte> bootBytes;
        bootRecord.write(bootBytes);

        for (ExportPack& pack: packs) {
            for (std::size_t i = 0; i < reached.size(); i++) {
                if (pack.file.side == reached[i].side) {
                    pack.writer.add({reached[i].id, reached[i].typeTag, reached[i].path, payloads[i]});
                }
            }
            if (pack.file.side == Side::Common) {
                pack.writer.setBootRecord(bootBytes);
            }
        }

        MountTable outputMounts;
        outputMounts.mount("runtime", runtimePath.parent_path());
        outputMounts.mount("export", exportFolder);
        FileAccess output{outputMounts};

        const std::string runtimeName = runtimePath.filename().string();
        FileStatus runtimeStatus;
        const std::error_code runtimeError = output.status("runtime://" + runtimeName, runtimeStatus);
        if (runtimeError) {
            TE_LOGGER_ERROR("The runtime executable {0} cannot be copied into the export: {1}", runtimePath.string(), runtimeError.message());
            return runtimeError;
        }
        if (runtimeStatus.isDirectory) {
            return FileError::IsADirectory;
        }

        const std::string projectFolder = "export://" + m_name;
        const std::error_code folderError = output.createDirectory(projectFolder);
        if (folderError && folderError != FileError::AlreadyExists) {
            return folderError;
        }

        // Windows locks a running executable, so a runtime still running fails here, before any pack changes.
        const std::error_code replaceError = replaceRuntime(output, projectFolder, runtimeName);
        if (replaceError) {
            return replaceError;
        }

        const std::string assetsFolder = projectFolder + "/assets";
        const std::error_code assetsError = output.createDirectory(assetsFolder);
        if (assetsError && assetsError != FileError::AlreadyExists) {
            return assetsError;
        }

        for (const ExportPack& pack: packs) {
            std::vector<std::byte> bytes;
            pack.writer.write(bytes);
            const std::error_code writeError = output.write(assetsFolder + "/" + pack.file.name, bytes);
            if (writeError) {
                return writeError;
            }
        }
        for (const ExportPackFile& file: PACK_FILES) {
            if (exportTarget->ships(file.side)) {
                continue;
            }
            const std::error_code removeError = output.remove(assetsFolder + "/" + file.name, false);
            if (removeError && removeError != FileError::NotFound) {
                return removeError;
            }
        }
        TE_LOGGER_INFO("Exported the project to {0}", (exportFolder / m_name).string());
        return {};
    }

    const std::filesystem::path& Project::root() const {
        return m_root;
    }

    const std::string& Project::name() const {
        return m_name;
    }

    // TODO: keep a startup scene per export target, and load and save each `[export.<target>]`
    // table, when the server targets land.
    ResourceId Project::getExportStartupScene(const Role target) const {
        return target == Role::Client ? m_clientStartupScene : ResourceId{};
    }

    void Project::setExportStartupScene(const Role target, const ResourceId id) {
        TE_CHECK(target == Role::Client, "Only the client export target exists so far");
        m_clientStartupScene = id;
    }

    ResourceId Project::getSystemSettings(const std::string_view system) const {
        const auto entry = std::ranges::find(m_systemSettings, system, &SystemSettingsEntry::system);
        if (entry == m_systemSettings.end()) {
            return ResourceId{};
        }
        return entry->settings;
    }

    const std::vector<SystemSettingsEntry>& Project::getSystemSettingsEntries() const {
        return m_systemSettings;
    }

    std::error_code Project::collectSystemSettings(const ExportTargetSides& target, const AssetIndex& index, std::vector<SystemSettingsEntry>& out) const {
        out.clear();
        for (const std::string_view system: target.settingsSystems) {
            const ResourceId id = getSystemSettings(system);
            if (!id.valid()) {
                return ProjectError::NoSystemSettings;
            }
            AssetRecord record;
            if (!index.find(id, record)) {
                return ProjectError::UnknownSystemSettings;
            }
            if (!target.ships(record.side)) {
                return ProjectError::SystemSettingsNotInTarget;
            }
            out.push_back(SystemSettingsEntry{std::string(system), id});
        }
        return {};
    }

    std::error_code Project::collectReachedAssets(
        const AssetRecord& scene,
        const std::span<const std::byte> sceneBytes,
        const std::span<const SystemSettingsEntry> systemSettings,
        const AssetIndex& index,
        const FileAccess& files,
        ComponentRegistry& registry,
        const ResourceCache& resources,
        std::vector<AssetRecord>& out,
        std::vector<std::vector<std::byte>>& payloads) const {
        Scene parsed(registry);
        SceneAsset asset;
        const std::error_code parseError = asset.read(sceneBytes, parsed);
        if (parseError) {
            return parseError;
        }
        std::vector<ResourceId> sceneReferences;
        asset.collectReferences(parsed, sceneReferences);

        std::vector<ExportReference> pending;
        for (const ResourceId reference: sceneReferences) {
            pending.push_back(ExportReference{scene.id, reference});
        }
        for (const SystemSettingsEntry& entry: systemSettings) {
            pending.push_back(ExportReference{scene.id, entry.settings});
        }

        std::vector<AssetRecord> reached = {scene};
        std::vector<std::vector<std::byte>> reachedPayloads(1);
        std::unordered_set<ResourceId> visited = {scene.id};
        std::vector<ResourceId> dependencies;
        // Grows while it is walked, so it is indexed rather than iterated.
        for (std::size_t next = 0; next < pending.size(); next++) {
            const ExportReference reference = pending[next];
            // Assets share dependencies and a reference can loop back to the scene, and PackWriter::add rejects an id added twice.
            const bool firstVisit = visited.insert(reference.id).second;
            if (!firstVisit) {
                continue;
            }
            AssetRecord record;
            if (!index.find(reference.id, record)) {
                TE_LOGGER_ERROR("{0:#018x} references {1:#018x}, which is not an indexed asset", reference.holder.value(), reference.id.value());
                return ProjectError::UnknownReference;
            }
            std::vector<std::byte> bytes;
            const std::error_code readError = files.read(record.path, bytes);
            if (readError) {
                return readError;
            }
            const std::error_code dependencyError = resources.listDependencies(bytes, dependencies);
            if (dependencyError) {
                TE_LOGGER_ERROR("Export cannot list the dependencies of {0}: {1}", record.path, dependencyError.message());
                return dependencyError;
            }
            for (const ResourceId dependency: dependencies) {
                pending.push_back(ExportReference{record.id, dependency});
            }
            reached.push_back(std::move(record));
            reachedPayloads.push_back(std::move(bytes));
        }
        out = std::move(reached);
        payloads = std::move(reachedPayloads);
        return {};
    }

    std::error_code Project::replaceRuntime(FileAccess& output, const std::string& projectFolder, const std::string& runtimeName) const {
        const std::string destination = projectFolder + "/" + runtimeName;
        const std::error_code removeError = output.remove(destination, false);
        if (removeError && removeError != FileError::NotFound) {
            TE_LOGGER_ERROR("Failed to replace the runtime in {0}: {1}", destination, removeError.message());
            return removeError;
        }
        return output.copy("runtime://" + runtimeName, destination);
    }

    bool Project::parseResourceId(const std::string_view text, ResourceId& out) const {
        if (text.size() != 18 || !text.starts_with("0x")) {
            return false;
        }
        std::uint64_t value = 0;
        const char* const digitsEnd = text.data() + text.size();
        const std::from_chars_result parsed = std::from_chars(text.data() + 2, digitsEnd, value, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != digitsEnd) {
            return false;
        }
        out = ResourceId(value);
        return true;
    }
}
