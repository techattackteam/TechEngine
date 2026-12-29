#include <project/ProjectError.hpp>

#include <string>

namespace TechEngine {
    namespace {
        class ProjectErrorCategory final : public std::error_category {
        public:
            const char* name() const noexcept override {
                return "project";
            }

            std::string message(const int value) const override {
                switch (static_cast<ProjectError>(value)) {
                    case ProjectError::ParseFailed:
                        return "file is not valid TOML";
                    case ProjectError::SchemaInvalid:
                        return "file does not match its schema";
                    case ProjectError::NoStartupScene:
                        return "export target names no startup scene";
                    case ProjectError::UnknownStartupScene:
                        return "export target's startup scene is not an indexed asset";
                    case ProjectError::StartupSceneNotInTarget:
                        return "export target's startup scene is on a side the target does not ship";
                    case ProjectError::UnknownReference:
                        return "an asset the export reaches references an asset that is not indexed";
                    case ProjectError::SourceUnreadable:
                        return "source file is not a model the importer can read";
                    case ProjectError::SourceHasNoMeshes:
                        return "source file has no mesh made of triangles";
                    case ProjectError::SourceCompressed:
                        return "source file uses a quantized or meshopt-compressed mesh extension";
                    case ProjectError::InvalidImportScale:
                        return "import scale is not a finite number above zero";
                    case ProjectError::UnsupportedImageType:
                        return "source file is not an image type the importer reads";
                    case ProjectError::SourceNotInAssets:
                        return "source file is not under a side folder of the assets folder";
                    case ProjectError::ImageUnreadable:
                        return "source file is not an image the decoder can read";
                    case ProjectError::UnsupportedDdsFormat:
                        return "DDS file holds a pixel format the importer does not decode";
                    case ProjectError::DeletesOpenScene:
                        return "delete would remove the open scene's file";
                    case ProjectError::CreateInProgress:
                        return "a create is still writing its files";
                    case ProjectError::DeletesEngineAsset:
                        return "delete would remove an engine asset, which a project cannot change";
                    case ProjectError::UnsupportedShaderType:
                        return "source file is not a .glsl shader";
                    case ProjectError::ShaderNotClient:
                        return "shader source is not under the client side of the assets folder";
                    case ProjectError::MalformedInclude:
                        return "shader source has an #include line with no quoted path";
                    case ProjectError::NoSystemSettings:
                        return "export target selects a system that project.toml names no settings asset for";
                    case ProjectError::UnknownSystemSettings:
                        return "a system's settings asset in project.toml is not an indexed asset";
                    case ProjectError::SystemSettingsNotInTarget:
                        return "a system's settings asset is on a side the export target does not ship";
                    case ProjectError::DeletesSystemSettings:
                        return "delete would remove a settings asset that project.toml names";
                    case ProjectError::ShaderHasNoStage:
                        return "shader source names no stage, such as .vert, .frag or .comp, before .glsl";
                    case ProjectError::ShaderStageMissing:
                        return "shader source has no source beside it for each other stage";
                    case ProjectError::ImportCancelled:
                        return "the create was cancelled";
                    case ProjectError::DeletesStartupScene:
                        return "delete would remove the startup scene that project.toml names";
                    case ProjectError::EditsEngineAsset:
                        return "edit would change an engine asset, which a project cannot change";
                    case ProjectError::FieldRefused:
                        return "the asset has no such field, or the field cannot hold the value";
                    case ProjectError::ShaderNameTaken:
                        return "compute shader source has a vertex or fragment source of the same name beside it";
                }
                return "unknown project error";
            }
        };
    }

    const std::error_category& projectErrorCategory() {
        static const ProjectErrorCategory category;
        return category;
    }

    std::error_code make_error_code(const ProjectError error) {
        return {static_cast<int>(error), projectErrorCategory()};
    }
}
