#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/FileError.hpp>

#include <assets/index/AssetIndex.hpp>
#include <edit/session/RememberedScenes.hpp>
#include <project/ProjectError.hpp>
#include <project/ResourceIdText.hpp>

#include <toml++/toml.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <utility>

namespace TechEngine {
    // TOML can spell nan and inf, and a camera placed at either never draws again.
    static bool readFinite(const toml::node_view<const toml::node> node, float& out) {
        const std::optional<double> value = node.value<double>();
        if (!value || !std::isfinite(*value) || std::abs(*value) > std::numeric_limits<float>::max()) {
            return false;
        }
        out = static_cast<float>(*value);
        return true;
    }

    std::error_code RememberedScenes::load(const FileAccess& files, const std::string_view path) {
        std::vector<std::byte> bytes;
        const std::error_code readError = files.read(path, bytes);
        if (readError == FileError::NotFound) {
            m_lastOpened = {};
            m_cameras.clear();
            return {};
        }
        if (readError) {
            return readError;
        }

        const std::string_view text = bytes.empty() ? std::string_view{} : std::string_view{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
        const toml::parse_result parsed = toml::parse(text);
        if (!parsed) {
            return ProjectError::ParseFailed;
        }

        ResourceId lastOpened;
        const auto lastOpenedNode = parsed["lastOpened"];
        if (lastOpenedNode) {
            const std::optional<std::string> idText = lastOpenedNode.value_exact<std::string>();
            if (!idText || !parseResourceId(*idText, lastOpened)) {
                return ProjectError::SchemaInvalid;
            }
        }

        std::vector<RememberedCamera> cameras;
        const auto camerasNode = parsed["cameras"];
        if (camerasNode) {
            const toml::table* camerasTable = camerasNode.as_table();
            if (camerasTable == nullptr) {
                return ProjectError::SchemaInvalid;
            }
            for (const auto& [key, node]: *camerasTable) {
                const toml::node_view<const toml::node> poseNode(node);
                const auto position = poseNode["position"];
                RememberedCamera camera;
                Vec3& point = camera.pose.position;
                const bool hasScene = parseResourceId(key.str(), camera.scene);
                const bool hasPosition = readFinite(position[0], point.x) && readFinite(position[1], point.y) && readFinite(position[2], point.z);
                const bool hasAngles = readFinite(poseNode["yaw"], camera.pose.yaw) && readFinite(poseNode["pitch"], camera.pose.pitch);
                if (!hasScene || !hasPosition || !hasAngles) {
                    return ProjectError::SchemaInvalid;
                }
                cameras.push_back(camera);
            }
        }

        m_lastOpened = lastOpened;
        m_cameras = std::move(cameras);
        return {};
    }

    std::error_code RememberedScenes::save(FileAccess& files, const std::string_view path) const {
        toml::table root;
        if (m_lastOpened.valid()) {
            root.insert_or_assign("lastOpened", formatResourceId(m_lastOpened));
        }
        if (!m_cameras.empty()) {
            toml::table cameras;
            for (const RememberedCamera& camera: m_cameras) {
                toml::table pose;
                pose.insert_or_assign("position", toml::array{camera.pose.position.x, camera.pose.position.y, camera.pose.position.z});
                pose.insert_or_assign("yaw", camera.pose.yaw);
                pose.insert_or_assign("pitch", camera.pose.pitch);
                cameras.insert_or_assign(formatResourceId(camera.scene), std::move(pose));
            }
            root.insert_or_assign("cameras", std::move(cameras));
        }

        std::ostringstream stream;
        stream << root;
        const std::string text = stream.str();
        const std::span bytes{reinterpret_cast<const std::byte*>(text.data()), text.size()};
        return files.write(path, bytes);
    }

    ResourceId RememberedScenes::getLastOpened() const {
        return m_lastOpened;
    }

    void RememberedScenes::setLastOpened(const ResourceId scene) {
        m_lastOpened = scene;
    }

    bool RememberedScenes::findCamera(const ResourceId scene, FlyCameraPose& out) const {
        const auto found = std::ranges::find(m_cameras, scene, &RememberedCamera::scene);
        if (found == m_cameras.end()) {
            return false;
        }
        out = found->pose;
        return true;
    }

    void RememberedScenes::setCamera(const ResourceId scene, const FlyCameraPose& pose) {
        const auto found = std::ranges::find(m_cameras, scene, &RememberedCamera::scene);
        if (found != m_cameras.end()) {
            found->pose = pose;
            return;
        }
        m_cameras.push_back(RememberedCamera{scene, pose});
    }

    void RememberedScenes::dropMissingCameras(const std::vector<AssetRecord>& records) {
        std::erase_if(m_cameras, [&records](const RememberedCamera& camera) {
            return std::ranges::find(records, camera.scene, &AssetRecord::id) == records.end();
        });
    }
}
