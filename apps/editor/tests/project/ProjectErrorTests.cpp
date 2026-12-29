#include <TechEngine/testing/ErrorCategoryChecks.hpp>

#include <project/ProjectError.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>

using TechEngine::ProjectError;

static constexpr std::array<ProjectError, 31> ALL_CODES{
    ProjectError::ParseFailed,      ProjectError::SchemaInvalid,        ProjectError::NoStartupScene,   ProjectError::UnknownStartupScene,   ProjectError::StartupSceneNotInTarget,   ProjectError::UnknownReference,
    ProjectError::SourceUnreadable, ProjectError::SourceHasNoMeshes,    ProjectError::SourceCompressed, ProjectError::InvalidImportScale,    ProjectError::UnsupportedImageType,      ProjectError::SourceNotInAssets,
    ProjectError::ImageUnreadable,  ProjectError::UnsupportedDdsFormat, ProjectError::DeletesOpenScene, ProjectError::CreateInProgress,      ProjectError::DeletesEngineAsset,        ProjectError::UnsupportedShaderType,
    ProjectError::ShaderNotClient,  ProjectError::MalformedInclude,     ProjectError::NoSystemSettings, ProjectError::UnknownSystemSettings, ProjectError::SystemSettingsNotInTarget, ProjectError::DeletesSystemSettings,
    ProjectError::ShaderHasNoStage, ProjectError::ShaderStageMissing,   ProjectError::ImportCancelled,  ProjectError::DeletesStartupScene,   ProjectError::EditsEngineAsset,          ProjectError::FieldRefused,
    ProjectError::ShaderNameTaken,
};

TEST_CASE("every ProjectError code converts into the project category", "[editor][project][projecterror]") {
    TechEngineTests::checkErrorCategory<ProjectError>(ALL_CODES, TechEngine::projectErrorCategory(), "project");
}
