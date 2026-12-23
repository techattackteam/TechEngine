#pragma once

#include <TechEngine/core/resources/ResourceId.hpp>

#include <edit/camera/FlyCamera.hpp>

#include <string_view>
#include <system_error>
#include <vector>

namespace TechEngine {
    class FileAccess;
    struct AssetRecord;

    struct RememberedCamera {
        ResourceId scene;
        FlyCameraPose pose;
    };

    class RememberedScenes {
    private:
        ResourceId m_lastOpened;
        std::vector<RememberedCamera> m_cameras;

    public:
        // A missing file is an empty one. A failed load leaves what it held.
        std::error_code load(const FileAccess& files, std::string_view path);

        std::error_code save(FileAccess& files, std::string_view path) const;

        ResourceId getLastOpened() const;

        void setLastOpened(ResourceId scene);

        // Leaves out unchanged when the scene has no pose.
        bool findCamera(ResourceId scene, FlyCameraPose& out) const;

        void setCamera(ResourceId scene, const FlyCameraPose& pose);

        void dropMissingCameras(const std::vector<AssetRecord>& records);
    };
}
