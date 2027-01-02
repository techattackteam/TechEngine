#include <TechEngine/core/renderer/AntiAliasing.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/renderer/Tonemap.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/core/serialization/Writer.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/core/texture/Texture.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/FileError.hpp>
#include <TechEngine/platform/files/MountTable.hpp>
#include <TechEngine/testing/LogCapture.hpp>
#include <TechEngine/testing/ScratchDirectory.hpp>

#include <assets/import/ShaderImporter.hpp>
#include <assets/index/AssetIndex.hpp>
#include <assets/index/AssetTestFiles.hpp>
#include <project/ProjectError.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

using TechEngine::FileError;
using TechEngine::ProjectError;
using TechEngine::ReadError;
using TechEngine::ResourceId;
using TechEngine::Shader;
using TechEngine::ShaderImporter;
using TechEngine::ShaderImportRequest;
using TechEngine::ShaderImportResult;
using TechEngine::ShaderStage;
using TechEngine::ShaderStageSource;
using TechEngine::Side;
using TechEngineTests::ScratchDirectory;

static constexpr std::uint64_t FIRST_TEST_ID = 0x5000;
static constexpr std::string_view FORWARD_SOURCE = "project://assets/client/Shaders/Forward.vert.glsl";
static constexpr std::string_view FORWARD_SHADER = "project://assets/client/Shaders/Forward.teshader";
static constexpr std::string_view FORWARD_SHADER_1 = "project://assets/client/Shaders/Forward_1.teshader";
static constexpr std::string_view FORWARD_TEXT = "#version 460 core\nvoid main() {\n}\n";
static constexpr std::string_view TILES_SOURCE = "project://assets/client/Shaders/Tiles.comp.glsl";
static constexpr std::string_view TILES_SHADER = "project://assets/client/Shaders/Tiles.teshader";
static constexpr std::string_view COMPUTE_TEXT = "layout(local_size_x = 8) in;\nvoid main() {\n}\n";
static constexpr std::string_view FRAGMENT_TEXT = "out vec4 color;\nvoid main() {\n}\n";

static const ShaderStageSource& stageIn(const Shader& shader, const ShaderStage stage) {
    const ShaderStageSource* found = shader.findStage(stage);
    REQUIRE(found != nullptr);
    return *found;
}

class ShaderImportFixture {
public:
    ScratchDirectory scratch;
    TechEngine::MountTable mounts;
    TechEngine::FileAccess files{mounts};
    std::uint64_t nextId = FIRST_TEST_ID;

    explicit ShaderImportFixture(const std::string_view name) : scratch(name) {
        mounts.mount("project", scratch.root() / "project");
        mounts.mount("engine", scratch.root() / "engine");
        scratch.makeDirectory("project/assets/client/Shaders");
        scratch.makeDirectory("engine/assets/client/Shaders");
    }

    ShaderImporter importer() {
        return ShaderImporter(files, [this] {
            return ResourceId{nextId++};
        });
    }

    std::error_code importFile(const std::string_view sourcePath, ShaderImportResult& out, const std::string_view name = {}) {
        ShaderImportRequest request;
        request.sourcePath = std::string(sourcePath);
        request.name = std::string(name);
        return importer().importFile(request, out);
    }

    std::error_code reimport(const std::string_view assetPath, ShaderImportResult& out) {
        return importer().reimport(assetPath, out);
    }

    std::vector<std::byte> readBytes(const std::string_view path) const {
        std::vector<std::byte> bytes;
        REQUIRE(files.read(path, bytes) == std::error_code{});
        return bytes;
    }

    void writeForward(const std::string_view vertexText, const std::string_view fragmentText = FRAGMENT_TEXT) {
        scratch.writeFile("project/assets/client/Shaders/Forward.vert.glsl", vertexText);
        scratch.writeFile("project/assets/client/Shaders/Forward.frag.glsl", fragmentText);
    }

    Shader readShader(const std::string_view path) const {
        Shader shader;
        REQUIRE(shader.read(readBytes(path)) == std::error_code{});
        return shader;
    }

    bool exists(const std::string_view relative) const {
        return std::filesystem::exists(scratch.root() / relative);
    }

    std::size_t shaderFileCount() const {
        std::size_t count = 0;
        for (const std::filesystem::directory_entry& entry: std::filesystem::recursive_directory_iterator(scratch.root())) {
            if (entry.path().extension() == ".teshader") {
                count++;
            }
        }
        return count;
    }
};

TEST_CASE("outputPath names the shader after its stage sources, or after a typed name", "[editor][assets][shader]") {
    CHECK(ShaderImporter::outputPath("project://assets/client/Forward.vert.glsl", "", 0) == "project://assets/client/Forward.teshader");
    CHECK(ShaderImporter::outputPath("project://assets/client/Forward.frag.glsl", "", 0) == "project://assets/client/Forward.teshader");
    CHECK(ShaderImporter::outputPath("engine://assets/client/Shaders/Forward.vert.glsl", "", 2) == "engine://assets/client/Shaders/Forward_2.teshader");
    CHECK(ShaderImporter::outputPath("project://assets/client/Forward.vert.glsl", "Opaque", 0) == "project://assets/client/Opaque.teshader");
    CHECK(ShaderImporter::outputPath("project://assets/client/Forward.vert.glsl", "Opaque", 1) == "project://assets/client/Opaque_1.teshader");
    CHECK(ShaderImporter::outputPath("project://assets/client/Tiles.comp.glsl", "", 0) == "project://assets/client/Tiles.teshader");
    CHECK(ShaderImporter::outputPath("project://assets/client/Common.glsl", "", 0) == "project://assets/client/Common.teshader");
}

TEST_CASE("toLf turns every CRLF into LF and keeps a lone CR", "[editor][assets][shader]") {
    std::string text = "a\r\nb\r\n\r\nc\rd\r\r\n";

    ShaderImporter::toLf(text);

    CHECK(text == "a\nb\n\nc\rd\r\n");

    std::string empty;
    ShaderImporter::toLf(empty);
    CHECK(empty.empty());
}

TEST_CASE("importing a stage source writes one shader beside it, with a new id, the import block and each stage's text", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportWrites"};
    fixture.writeForward(FORWARD_TEXT);
    ShaderImportResult result;

    REQUIRE(fixture.importFile(FORWARD_SOURCE, result) == std::error_code{});

    const Shader shader = fixture.readShader(FORWARD_SHADER);
    CHECK(shader.id == ResourceId{FIRST_TEST_ID});
    CHECK(shader.importBlock.sourcePath == "assets/client/Shaders/Forward.vert.glsl");
    CHECK(shader.importBlock.sourceIndex == 0);
    CHECK(shader.importBlock.sourceName.empty());
    CHECK(shader.importBlock.settings == TechEngine::ImportSettings{});
    CHECK(stageIn(shader, ShaderStage::Vertex).includePaths.empty());
    CHECK(stageIn(shader, ShaderStage::Vertex).source == FORWARD_TEXT);
    CHECK(stageIn(shader, ShaderStage::Vertex).sourcePath == "assets/client/Shaders/Forward.vert.glsl");
    CHECK(stageIn(shader, ShaderStage::Fragment).source == FRAGMENT_TEXT);
    CHECK(stageIn(shader, ShaderStage::Fragment).sourcePath == "assets/client/Shaders/Forward.frag.glsl");
    CHECK(stageIn(shader, ShaderStage::Fragment).includePaths.empty());
    CHECK(shader.stages.size() == 2);

    REQUIRE(result.records.size() == 1);
    CHECK(result.records[0].id == ResourceId{FIRST_TEST_ID});
    CHECK(result.records[0].typeTag == TechEngine::SHADER_TYPE_TAG);
    CHECK(result.records[0].side == Side::Client);
    CHECK(result.records[0].path == FORWARD_SHADER);
    CHECK(fixture.shaderFileCount() == 1);
}

TEST_CASE("the shader loader reads what the importer wrote and names no dependencies", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportLoads"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Common.glsl", "const float PI = 3.14159265;\n");
    fixture.writeForward("#version 460 core\n#include \"Common.glsl\"\nvoid main() {\n}\n");
    ShaderImportResult result;
    REQUIRE(fixture.importFile(FORWARD_SOURCE, result) == std::error_code{});

    Shader payload;
    std::vector<ResourceId> dependencies{ResourceId{0x99}};

    REQUIRE(Shader::loadPayload(fixture.readBytes(FORWARD_SHADER), &payload, dependencies) == std::error_code{});

    CHECK(payload == fixture.readShader(FORWARD_SHADER));
    CHECK(payload.id == ResourceId{FIRST_TEST_ID});
    CHECK(stageIn(payload, ShaderStage::Vertex).source == "#version 460 core\nconst float PI = 3.14159265;\nvoid main() {\n}\n");
    CHECK(dependencies.empty());
}

TEST_CASE("an import stores LF line endings for the source and every include", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportLineEndings"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Common.glsl", "float a;\r\nfloat b;\r\n");
    fixture.writeForward("#version 460 core\r\n#include \"Common.glsl\"\r\nvoid main() {\r\n}\r\n");
    ShaderImportResult result;

    REQUIRE(fixture.importFile(FORWARD_SOURCE, result) == std::error_code{});

    const Shader shader = fixture.readShader(FORWARD_SHADER);
    CHECK(stageIn(shader, ShaderStage::Vertex).source == "#version 460 core\nfloat a;\nfloat b;\nvoid main() {\n}\n");
    CHECK(stageIn(shader, ShaderStage::Vertex).source.find('\r') == std::string::npos);
}

TEST_CASE("an #include is replaced by the included file's text, found relative to the including file", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportIncludes"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Common.glsl", "// common\n");
    fixture.scratch.writeFile("project/assets/client/Shaders/Lighting/Lobes.glsl", "// lobes\n#include \"Brdf.glsl\"\n// lobes end\n");
    fixture.scratch.writeFile("project/assets/client/Shaders/Lighting/Brdf.glsl", "// brdf\n");
    fixture.writeForward("#version 460 core\n#include \"Common.glsl\"\n#include \"Lighting/Lobes.glsl\"\nvoid main() {\n}\n");
    ShaderImportResult result;

    REQUIRE(fixture.importFile(FORWARD_SOURCE, result) == std::error_code{});

    const Shader shader = fixture.readShader(FORWARD_SHADER);
    CHECK(stageIn(shader, ShaderStage::Vertex).source == "#version 460 core\n// common\n// lobes\n// brdf\n// lobes end\nvoid main() {\n}\n");
    const std::vector<std::string> expectedIncludes{"assets/client/Shaders/Common.glsl", "assets/client/Shaders/Lighting/Lobes.glsl", "assets/client/Shaders/Lighting/Brdf.glsl"};
    CHECK(stageIn(shader, ShaderStage::Vertex).includePaths == expectedIncludes);
    CHECK(shader.importBlock.sourcePath == "assets/client/Shaders/Forward.vert.glsl");
}

TEST_CASE("a directive shorter than include, or one that only starts like it, stays in the source as it is", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportShortDirectives"};
    static constexpr std::string_view SOURCE = "#version 460 core\n#if 1\n#endif\n#\n# else\n#includes \"Common.glsl\"\nvoid main() {\n}\n#endif";
    fixture.writeForward(SOURCE);
    ShaderImportResult result;

    REQUIRE(fixture.importFile(FORWARD_SOURCE, result) == std::error_code{});

    const Shader shader = fixture.readShader(FORWARD_SHADER);
    CHECK(stageIn(shader, ShaderStage::Vertex).source == SOURCE);
    CHECK(stageIn(shader, ShaderStage::Vertex).includePaths.empty());
}

TEST_CASE("an include not found beside the including file is found from the client folder", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportFromRoot"};
    fixture.scratch.writeFile("project/assets/client/Helpers/Math.glsl", "// math\n");
    fixture.scratch.writeFile("project/assets/client/Shaders/Lighting/Lobes.glsl", "#include \"Helpers/Math.glsl\"\n// lobes\n");
    fixture.writeForward("#include \"Lighting/Lobes.glsl\"\nvoid main() {\n}\n");
    ShaderImportResult result;

    REQUIRE(fixture.importFile(FORWARD_SOURCE, result) == std::error_code{});

    const Shader shader = fixture.readShader(FORWARD_SHADER);
    CHECK(stageIn(shader, ShaderStage::Vertex).source == "// math\n// lobes\nvoid main() {\n}\n");
    const std::vector<std::string> expectedIncludes{"assets/client/Shaders/Lighting/Lobes.glsl", "assets/client/Helpers/Math.glsl"};
    CHECK(stageIn(shader, ShaderStage::Vertex).includePaths == expectedIncludes);
}

TEST_CASE("a file beside the including file wins over the same path from the client folder", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportBesideWins"};
    fixture.scratch.writeFile("project/assets/client/Helpers/Math.glsl", "// root math\n");
    fixture.scratch.writeFile("project/assets/client/Shaders/Helpers/Math.glsl", "// beside math\n");
    fixture.writeForward("#include \"Helpers/Math.glsl\"\n");
    ShaderImportResult result;

    REQUIRE(fixture.importFile(FORWARD_SOURCE, result) == std::error_code{});

    const Shader shader = fixture.readShader(FORWARD_SHADER);
    CHECK(stageIn(shader, ShaderStage::Vertex).source == "// beside math\n");
    CHECK(stageIn(shader, ShaderStage::Vertex).includePaths == std::vector<std::string>{"assets/client/Shaders/Helpers/Math.glsl"});
}

TEST_CASE("one file reached beside and from the client folder is pasted once", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportBothWays"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Common.glsl", "// common\n");
    fixture.scratch.writeFile("project/assets/client/Shaders/Lighting/Lobes.glsl", "#include \"Shaders/Common.glsl\"\n// lobes\n");
    fixture.writeForward("#include \"Common.glsl\"\n#include \"Lighting/Lobes.glsl\"\n");
    ShaderImportResult result;

    REQUIRE(fixture.importFile(FORWARD_SOURCE, result) == std::error_code{});

    const Shader shader = fixture.readShader(FORWARD_SHADER);
    CHECK(stageIn(shader, ShaderStage::Vertex).source == "// common\n// lobes\n");
    const std::vector<std::string> expectedIncludes{"assets/client/Shaders/Common.glsl", "assets/client/Shaders/Lighting/Lobes.glsl"};
    CHECK(stageIn(shader, ShaderStage::Vertex).includePaths == expectedIncludes);
}

TEST_CASE("an engine shader's include is found from the engine's client folder, never the project's", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderImportEngineRoot"};
    fixture.scratch.writeFile("engine/assets/client/Helpers/Math.glsl", "// engine math\n");
    fixture.scratch.writeFile("project/assets/client/Helpers/Math.glsl", "// project math\n");
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.vert.glsl", "#include \"Helpers/Math.glsl\"\n");
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.frag.glsl", FRAGMENT_TEXT);
    ShaderImportResult result;

    REQUIRE(fixture.importFile("engine://assets/client/Shaders/Forward.vert.glsl", result) == std::error_code{});

    CHECK(stageIn(fixture.readShader("engine://assets/client/Shaders/Forward.teshader"), ShaderStage::Vertex).source == "// engine math\n");
}

TEST_CASE("an include found neither beside the file nor from the client folder returns NotFound", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportNowhere"};
    fixture.scratch.writeFile("project/assets/common/Helpers/Math.glsl", "// common math\n");
    fixture.writeForward("#include \"Helpers/Math.glsl\"\n");
    ShaderImportResult result;

    CHECK(fixture.importFile(FORWARD_SOURCE, result) == FileError::NotFound);
    CHECK(fixture.shaderFileCount() == 0);
}

TEST_CASE("a file included twice is pasted once, at its first #include, and listed once", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportIncludedTwice"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Common.glsl", "// common\n");
    fixture.scratch.writeFile("project/assets/client/Shaders/Lobes.glsl", "#include \"Common.glsl\"\n// lobes\n");
    fixture.writeForward("#include \"Lobes.glsl\"\n#include \"Common.glsl\"\nvoid main() {\n}\n");
    ShaderImportResult result;

    REQUIRE(fixture.importFile(FORWARD_SOURCE, result) == std::error_code{});

    const Shader shader = fixture.readShader(FORWARD_SHADER);
    CHECK(stageIn(shader, ShaderStage::Vertex).source == "// common\n// lobes\nvoid main() {\n}\n");
    const std::vector<std::string> expectedIncludes{"assets/client/Shaders/Lobes.glsl", "assets/client/Shaders/Common.glsl"};
    CHECK(stageIn(shader, ShaderStage::Vertex).includePaths == expectedIncludes);
}

TEST_CASE("an include cycle is pasted once around and imports", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportCycle"};
    fixture.scratch.writeFile("project/assets/client/Shaders/A.glsl", "// a\n#include \"B.glsl\"\n");
    fixture.scratch.writeFile("project/assets/client/Shaders/B.glsl", "// b\n#include \"A.glsl\"\n");
    std::string_view text;
    std::string_view expected;

    SECTION("two includes name each other") {
        text = "#include \"A.glsl\"\nvoid main() {}\n";
        expected = "// a\n// b\nvoid main() {}\n";
    }

    SECTION("an include names the source") {
        fixture.scratch.writeFile("project/assets/client/Shaders/A.glsl", "// a\n#include \"Forward.vert.glsl\"\n");
        text = "// forward\n#include \"A.glsl\"\n";
        expected = "// forward\n// a\n";
    }

    SECTION("the source names itself") {
        text = "// forward\n#include \"Forward.vert.glsl\"\n";
        expected = "// forward\n";
    }

    fixture.writeForward(text);
    ShaderImportResult result;

    REQUIRE(fixture.importFile(FORWARD_SOURCE, result) == std::error_code{});

    const Shader shader = fixture.readShader(FORWARD_SHADER);
    CHECK(stageIn(shader, ShaderStage::Vertex).source == expected);
    CHECK(std::ranges::find(stageIn(shader, ShaderStage::Vertex).includePaths, std::string("assets/client/Shaders/Forward.vert.glsl")) == stageIn(shader, ShaderStage::Vertex).includePaths.end());
}

TEST_CASE("an #include line with no quoted path is refused and writes nothing", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportMalformedInclude"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Common.glsl", "// common\n");
    std::string_view text;

    SECTION("no quotes") {
        text = "#include Common.glsl\nvoid main() {}\n";
    }

    SECTION("no closing quote") {
        text = "#include \"Common.glsl\nvoid main() {}\n";
    }

    SECTION("nothing after the directive") {
        text = "#include\nvoid main() {}\n";
    }

    SECTION("in an included file") {
        fixture.scratch.writeFile("project/assets/client/Shaders/Bad.glsl", "#include Common.glsl\n");
        text = "#include \"Bad.glsl\"\nvoid main() {}\n";
    }

    fixture.writeForward(text);
    ShaderImportResult result;

    CHECK(fixture.importFile(FORWARD_SOURCE, result) == ProjectError::MalformedInclude);
    CHECK(result.records.empty());
    CHECK(fixture.shaderFileCount() == 0);
}

TEST_CASE("an include that is missing returns the read error and writes nothing", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportMissingInclude"};
    fixture.writeForward("#include \"Gone.glsl\"\nvoid main() {}\n");
    ShaderImportResult result;

    CHECK(fixture.importFile(FORWARD_SOURCE, result) == FileError::NotFound);
    CHECK(result.records.empty());
    CHECK(fixture.shaderFileCount() == 0);
}

TEST_CASE("a missing source returns the read error and writes nothing", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportMissingSource"};
    ShaderImportResult result;

    CHECK(fixture.importFile(FORWARD_SOURCE, result) == FileError::NotFound);
    CHECK(fixture.shaderFileCount() == 0);
    CHECK(fixture.nextId == FIRST_TEST_ID);
}

TEST_CASE("a second import of the same source writes a new shader at the next free name with a new id", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportTwice"};
    fixture.writeForward(FORWARD_TEXT);
    ShaderImportResult first;
    ShaderImportResult second;

    REQUIRE(fixture.importFile(FORWARD_SOURCE, first) == std::error_code{});
    REQUIRE(fixture.importFile(FORWARD_SOURCE, second) == std::error_code{});

    CHECK(fixture.readShader(FORWARD_SHADER).id == ResourceId{FIRST_TEST_ID});
    CHECK(fixture.readShader(FORWARD_SHADER_1).id == ResourceId{FIRST_TEST_ID + 1});
    REQUIRE(second.records.size() == 1);
    CHECK(second.records[0].path == FORWARD_SHADER_1);
}

TEST_CASE("a typed name replaces the source's name", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportTypedName"};
    fixture.writeForward(FORWARD_TEXT);
    ShaderImportResult result;

    REQUIRE(fixture.importFile(FORWARD_SOURCE, result, "Opaque") == std::error_code{});

    CHECK(fixture.exists("project/assets/client/Shaders/Opaque.teshader"));
    CHECK_FALSE(fixture.exists("project/assets/client/Shaders/Forward.teshader"));
    CHECK(fixture.readShader("project://assets/client/Shaders/Opaque.teshader").importBlock.sourcePath == "assets/client/Shaders/Forward.vert.glsl");
}

TEST_CASE("a source that is not .glsl is refused and writes nothing", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportNotGlsl"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Forward.vert", FORWARD_TEXT);
    fixture.scratch.writeFile("project/assets/client/Shaders/Forward", FORWARD_TEXT);
    ShaderImportResult result;

    CHECK(fixture.importFile("project://assets/client/Shaders/Forward.vert", result) == ProjectError::UnsupportedShaderType);
    CHECK(fixture.importFile("project://assets/client/Shaders/Forward", result) == ProjectError::UnsupportedShaderType);
    CHECK(fixture.shaderFileCount() == 0);
}

TEST_CASE("a stage and a .GLSL extension in capitals make a stage source", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportUpperCase"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Forward.VERT.GLSL", FORWARD_TEXT);
    fixture.scratch.writeFile("project/assets/client/Shaders/Forward.frag.glsl", FRAGMENT_TEXT);
    ShaderImportResult result;

    REQUIRE(fixture.importFile("project://assets/client/Shaders/Forward.VERT.GLSL", result) == std::error_code{});

    CHECK(fixture.exists("project/assets/client/Shaders/Forward.teshader"));
    const Shader shader = fixture.readShader(FORWARD_SHADER);
    CHECK(stageIn(shader, ShaderStage::Vertex).sourcePath == "assets/client/Shaders/Forward.VERT.GLSL");
    CHECK(stageIn(shader, ShaderStage::Fragment).sourcePath == "assets/client/Shaders/Forward.frag.glsl");
}

TEST_CASE("a source that is not on the client side is refused and writes nothing", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportNotClient"};
    fixture.scratch.writeFile("project/assets/common/Forward.vert.glsl", FORWARD_TEXT);
    fixture.scratch.writeFile("project/assets/server/Forward.vert.glsl", FORWARD_TEXT);
    fixture.scratch.writeFile("project/Shaders/Forward.vert.glsl", FORWARD_TEXT);
    ShaderImportResult result;

    CHECK(fixture.importFile("project://assets/common/Forward.vert.glsl", result) == ProjectError::ShaderNotClient);
    CHECK(fixture.importFile("project://assets/server/Forward.vert.glsl", result) == ProjectError::ShaderNotClient);
    CHECK(fixture.importFile("project://Shaders/Forward.vert.glsl", result) == ProjectError::SourceNotInAssets);
    CHECK(fixture.shaderFileCount() == 0);
    CHECK(fixture.nextId == FIRST_TEST_ID);
}

TEST_CASE("a re-import keeps the id and rewrites the shader in place with the source's new text", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderReimportKeepsId"};
    fixture.writeForward(FORWARD_TEXT);
    ShaderImportResult imported;
    REQUIRE(fixture.importFile(FORWARD_SOURCE, imported) == std::error_code{});
    const Shader before = fixture.readShader(FORWARD_SHADER);
    const std::uint64_t idsDrawn = fixture.nextId;

    fixture.writeForward("#version 460 core\nvoid main() {\n    discard;\n}\n");
    ShaderImportResult result;

    REQUIRE(fixture.reimport(FORWARD_SHADER, result) == std::error_code{});

    const Shader after = fixture.readShader(FORWARD_SHADER);
    CHECK(after.id == before.id);
    CHECK(after.importBlock == before.importBlock);
    CHECK(stageIn(after, ShaderStage::Vertex).source == "#version 460 core\nvoid main() {\n    discard;\n}\n");
    CHECK(fixture.nextId == idsDrawn);
    CHECK_FALSE(fixture.exists("project/assets/client/Shaders/Forward_1.teshader"));
    CHECK(fixture.shaderFileCount() == 1);

    REQUIRE(result.records.size() == 1);
    CHECK(result.records[0].id == before.id);
    CHECK(result.records[0].typeTag == TechEngine::SHADER_TYPE_TAG);
    CHECK(result.records[0].side == Side::Client);
    CHECK(result.records[0].path == FORWARD_SHADER);
}

TEST_CASE("a re-import of a shader whose sources and includes did not change writes nothing and returns no record", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderReimportUnchanged"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Common.glsl", "// common\n");
    fixture.writeForward("#include \"Common.glsl\"\n// vertex\n", "#include \"Common.glsl\"\n// fragment\n");
    ShaderImportResult imported;
    REQUIRE(fixture.importFile(FORWARD_SOURCE, imported) == std::error_code{});
    const std::vector<std::byte> before = fixture.readBytes(FORWARD_SHADER);
    const std::filesystem::path file = fixture.scratch.root() / "project/assets/client/Shaders/Forward.teshader";
    const std::filesystem::file_time_type past = std::filesystem::last_write_time(file) - std::chrono::hours(24);
    std::filesystem::last_write_time(file, past);
    ShaderImportResult result;

    REQUIRE(fixture.reimport(FORWARD_SHADER, result) == std::error_code{});

    CHECK(result.records.empty());
    CHECK(std::filesystem::last_write_time(file) == past);
    CHECK(fixture.readBytes(FORWARD_SHADER) == before);
}

TEST_CASE("a re-import picks up an include the source gained and drops one it lost", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderReimportIncludes"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Old.glsl", "// old\n");
    fixture.scratch.writeFile("project/assets/client/Shaders/New.glsl", "// new\n");
    fixture.writeForward("#include \"Old.glsl\"\n");
    ShaderImportResult imported;
    REQUIRE(fixture.importFile(FORWARD_SOURCE, imported) == std::error_code{});

    fixture.writeForward("#include \"New.glsl\"\n");
    ShaderImportResult result;

    REQUIRE(fixture.reimport(FORWARD_SHADER, result) == std::error_code{});

    const Shader shader = fixture.readShader(FORWARD_SHADER);
    CHECK(stageIn(shader, ShaderStage::Vertex).source == "// new\n");
    CHECK(stageIn(shader, ShaderStage::Vertex).includePaths == std::vector<std::string>{"assets/client/Shaders/New.glsl"});
}

TEST_CASE("a re-import reads an included file's new text even when the source is unchanged", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderReimportIncludeChanged"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Common.glsl", "// first\n");
    fixture.writeForward("#include \"Common.glsl\"\n");
    ShaderImportResult imported;
    REQUIRE(fixture.importFile(FORWARD_SOURCE, imported) == std::error_code{});

    fixture.scratch.writeFile("project/assets/client/Shaders/Common.glsl", "// second\n");
    ShaderImportResult result;

    REQUIRE(fixture.reimport(FORWARD_SHADER, result) == std::error_code{});

    CHECK(stageIn(fixture.readShader(FORWARD_SHADER), ShaderStage::Vertex).source == "// second\n");
    CHECK(result.records.size() == 1);
}

TEST_CASE("a re-import of an engine shader reads its source from the engine root", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderReimportEngine"};
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.vert.glsl", "// engine, first\n");
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.frag.glsl", FRAGMENT_TEXT);
    fixture.writeForward("// project\n");
    ShaderImportResult imported;
    REQUIRE(fixture.importFile("engine://assets/client/Shaders/Forward.vert.glsl", imported) == std::error_code{});
    REQUIRE(imported.records.size() == 1);
    CHECK(imported.records[0].path == "engine://assets/client/Shaders/Forward.teshader");

    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.vert.glsl", "// engine, second\n");
    ShaderImportResult result;

    REQUIRE(fixture.reimport("engine://assets/client/Shaders/Forward.teshader", result) == std::error_code{});

    const Shader shader = fixture.readShader("engine://assets/client/Shaders/Forward.teshader");
    CHECK(stageIn(shader, ShaderStage::Vertex).source == "// engine, second\n");
    CHECK(shader.importBlock.sourcePath == "assets/client/Shaders/Forward.vert.glsl");
    CHECK_FALSE(fixture.exists("project/assets/client/Shaders/Forward.teshader"));
}

TEST_CASE("a failed re-import leaves the shader as it was", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderReimportFails"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Common.glsl", "// common\n");
    fixture.writeForward("#include \"Common.glsl\"\n");
    ShaderImportResult imported;
    REQUIRE(fixture.importFile(FORWARD_SOURCE, imported) == std::error_code{});
    const std::vector<std::byte> before = fixture.readBytes(FORWARD_SHADER);
    std::error_code expected;

    SECTION("the source is gone") {
        std::filesystem::remove(fixture.scratch.root() / "project/assets/client/Shaders/Forward.vert.glsl");
        expected = FileError::NotFound;
    }

    SECTION("an include is gone") {
        std::filesystem::remove(fixture.scratch.root() / "project/assets/client/Shaders/Common.glsl");
        expected = FileError::NotFound;
    }

    SECTION("the source gained a malformed include") {
        fixture.writeForward("#include Common.glsl\n");
        expected = ProjectError::MalformedInclude;
    }

    ShaderImportResult result;
    CHECK(fixture.reimport(FORWARD_SHADER, result) == expected);
    CHECK(result.records.empty());
    CHECK(fixture.readBytes(FORWARD_SHADER) == before);
}

TEST_CASE("importing the fragment source writes the same shader as importing the vertex source", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportFromFragment"};
    fixture.writeForward(FORWARD_TEXT);
    ShaderImportResult result;

    REQUIRE(fixture.importFile("project://assets/client/Shaders/Forward.frag.glsl", result) == std::error_code{});

    REQUIRE(result.records.size() == 1);
    CHECK(result.records[0].path == FORWARD_SHADER);
    const Shader shader = fixture.readShader(FORWARD_SHADER);
    CHECK(shader.importBlock.sourcePath == "assets/client/Shaders/Forward.vert.glsl");
    REQUIRE(shader.stages.size() == 2);
    CHECK(shader.stages[0].stage == ShaderStage::Vertex);
    CHECK(shader.stages[1].stage == ShaderStage::Fragment);
    CHECK(fixture.shaderFileCount() == 1);
}

TEST_CASE("each stage is flattened on its own, with its own includes", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportStageIncludes"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Common.glsl", "// common\n");
    fixture.scratch.writeFile("project/assets/client/Shaders/Lighting.glsl", "// lighting\n");
    fixture.writeForward("#include \"Common.glsl\"\n// vertex\n", "#include \"Common.glsl\"\n#include \"Lighting.glsl\"\n// fragment\n");
    ShaderImportResult result;

    REQUIRE(fixture.importFile(FORWARD_SOURCE, result) == std::error_code{});

    const Shader shader = fixture.readShader(FORWARD_SHADER);
    CHECK(stageIn(shader, ShaderStage::Vertex).source == "// common\n// vertex\n");
    CHECK(stageIn(shader, ShaderStage::Vertex).includePaths == std::vector<std::string>{"assets/client/Shaders/Common.glsl"});
    CHECK(stageIn(shader, ShaderStage::Fragment).source == "// common\n// lighting\n// fragment\n");
    const std::vector<std::string> fragmentIncludes{"assets/client/Shaders/Common.glsl", "assets/client/Shaders/Lighting.glsl"};
    CHECK(stageIn(shader, ShaderStage::Fragment).includePaths == fragmentIncludes);
}

TEST_CASE("a stage source whose other stage has no source beside it is refused and writes nothing", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportLoneStage"};
    std::string_view source;

    SECTION("a vertex source alone") {
        fixture.scratch.writeFile("project/assets/client/Shaders/Forward.vert.glsl", FORWARD_TEXT);
        source = FORWARD_SOURCE;
    }

    SECTION("a fragment source alone") {
        fixture.scratch.writeFile("project/assets/client/Shaders/Forward.frag.glsl", FRAGMENT_TEXT);
        source = "project://assets/client/Shaders/Forward.frag.glsl";
    }

    SECTION("the other stage under another name") {
        fixture.scratch.writeFile("project/assets/client/Shaders/Forward.vert.glsl", FORWARD_TEXT);
        fixture.scratch.writeFile("project/assets/client/Shaders/Opaque.frag.glsl", FRAGMENT_TEXT);
        source = FORWARD_SOURCE;
    }

    ShaderImportResult result;
    CHECK(fixture.importFile(source, result) == ProjectError::ShaderStageMissing);
    CHECK(result.records.empty());
    CHECK(fixture.shaderFileCount() == 0);
    CHECK(fixture.nextId == FIRST_TEST_ID);
}

TEST_CASE("a .glsl with no stage in its name is refused and writes nothing", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderImportNoStage"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Common.glsl", "// common\n");
    fixture.scratch.writeFile("project/assets/client/Shaders/Forward.lit.glsl", "// lit\n");
    ShaderImportResult result;

    CHECK(fixture.importFile("project://assets/client/Shaders/Common.glsl", result) == ProjectError::ShaderHasNoStage);
    CHECK(fixture.importFile("project://assets/client/Shaders/Forward.lit.glsl", result) == ProjectError::ShaderHasNoStage);
    CHECK(result.records.empty());
    CHECK(fixture.shaderFileCount() == 0);
}

TEST_CASE("a re-import reads each stage from its own source", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderReimportStages"};
    fixture.writeForward("// vertex, first\n", "// fragment, first\n");
    ShaderImportResult imported;
    REQUIRE(fixture.importFile(FORWARD_SOURCE, imported) == std::error_code{});
    const Shader before = fixture.readShader(FORWARD_SHADER);

    fixture.scratch.writeFile("project/assets/client/Shaders/Forward.frag.glsl", "// fragment, second\n");
    ShaderImportResult result;

    REQUIRE(fixture.reimport(FORWARD_SHADER, result) == std::error_code{});

    const Shader after = fixture.readShader(FORWARD_SHADER);
    CHECK(after.id == before.id);
    CHECK(stageIn(after, ShaderStage::Vertex).source == "// vertex, first\n");
    CHECK(stageIn(after, ShaderStage::Fragment).source == "// fragment, second\n");
    CHECK(stageIn(after, ShaderStage::Fragment).sourcePath == "assets/client/Shaders/Forward.frag.glsl");
}

TEST_CASE("a re-import whose fragment source is gone returns the read error and leaves the shader as it was", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderReimportFragmentGone"};
    fixture.writeForward(FORWARD_TEXT);
    ShaderImportResult imported;
    REQUIRE(fixture.importFile(FORWARD_SOURCE, imported) == std::error_code{});
    const std::vector<std::byte> before = fixture.readBytes(FORWARD_SHADER);
    std::filesystem::remove(fixture.scratch.root() / "project/assets/client/Shaders/Forward.frag.glsl");
    ShaderImportResult result;

    CHECK(fixture.reimport(FORWARD_SHADER, result) == FileError::NotFound);
    CHECK(result.records.empty());
    CHECK(fixture.readBytes(FORWARD_SHADER) == before);
}

TEST_CASE("a re-import of a file that is not a shader returns its read error and changes nothing", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderReimportNotShader"};
    const std::vector<std::byte> texture = TechEngineTests::assetBytes(TechEngine::TEXTURE_KIND, ResourceId(0x77), "");
    TechEngineTests::writeBytes(fixture.scratch, "project/assets/client/Shaders/Wall.teshader", texture);
    ShaderImportResult result;

    CHECK(fixture.reimport("project://assets/client/Shaders/Wall.teshader", result) == ReadError::BadMagic);
    CHECK(result.records.empty());
    CHECK(fixture.readBytes("project://assets/client/Shaders/Wall.teshader") == texture);
}

TEST_CASE("a re-import of a shader that is gone returns the read error", "[editor][assets][shader][os]") {
    ShaderImportFixture fixture{"shaderReimportGone"};
    ShaderImportResult result;

    CHECK(fixture.reimport(FORWARD_SHADER, result) == FileError::NotFound);
    CHECK(fixture.shaderFileCount() == 0);
}

TEST_CASE("importing a compute source writes a shader with one compute stage, its includes flattened", "[editor][assets][shader][compute][os]") {
    ShaderImportFixture fixture{"shaderImportCompute"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Common.glsl", "// common\n");
    fixture.scratch.writeFile("project/assets/client/Shaders/Tiles.comp.glsl", "#include \"Common.glsl\"\nvoid main() {\n}\n");
    ShaderImportResult result;

    REQUIRE(fixture.importFile(TILES_SOURCE, result) == std::error_code{});

    const Shader shader = fixture.readShader(TILES_SHADER);
    CHECK(shader.id == ResourceId{FIRST_TEST_ID});
    CHECK(shader.importBlock.sourcePath == "assets/client/Shaders/Tiles.comp.glsl");
    REQUIRE(shader.stages.size() == 1);
    CHECK(stageIn(shader, ShaderStage::Compute).sourcePath == "assets/client/Shaders/Tiles.comp.glsl");
    CHECK(stageIn(shader, ShaderStage::Compute).source == "// common\nvoid main() {\n}\n");
    CHECK(stageIn(shader, ShaderStage::Compute).includePaths == std::vector<std::string>{"assets/client/Shaders/Common.glsl"});
    REQUIRE(result.records.size() == 1);
    CHECK(result.records[0].id == ResourceId{FIRST_TEST_ID});
    CHECK(result.records[0].typeTag == TechEngine::SHADER_TYPE_TAG);
    CHECK(result.records[0].side == Side::Client);
    CHECK(result.records[0].path == TILES_SHADER);
    CHECK(fixture.shaderFileCount() == 1);
}

TEST_CASE("a compute source that shares its folder and name with another stage's source is refused and writes nothing", "[editor][assets][shader][compute][os]") {
    ShaderImportFixture fixture{"shaderImportComputeNameTaken"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Tiles.comp.glsl", COMPUTE_TEXT);

    SECTION("a vertex source") {
        fixture.scratch.writeFile("project/assets/client/Shaders/Tiles.vert.glsl", FORWARD_TEXT);
    }

    SECTION("a fragment source") {
        fixture.scratch.writeFile("project/assets/client/Shaders/Tiles.frag.glsl", FRAGMENT_TEXT);
    }

    SECTION("a pair") {
        fixture.scratch.writeFile("project/assets/client/Shaders/Tiles.vert.glsl", FORWARD_TEXT);
        fixture.scratch.writeFile("project/assets/client/Shaders/Tiles.frag.glsl", FRAGMENT_TEXT);
    }

    ShaderImportResult result;
    CHECK(fixture.importFile(TILES_SOURCE, result) == ProjectError::ShaderNameTaken);
    CHECK(result.records.empty());
    CHECK(fixture.shaderFileCount() == 0);
    CHECK(fixture.nextId == FIRST_TEST_ID);
}

TEST_CASE("a compute source of a pair's name in another folder imports", "[editor][assets][shader][compute][os]") {
    ShaderImportFixture fixture{"shaderImportComputeOtherFolder"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Tiles.comp.glsl", COMPUTE_TEXT);
    fixture.scratch.writeFile("project/assets/client/Shaders/Debug/Tiles.vert.glsl", FORWARD_TEXT);
    fixture.scratch.writeFile("project/assets/client/Shaders/Debug/Tiles.frag.glsl", FRAGMENT_TEXT);
    ShaderImportResult result;

    REQUIRE(fixture.importFile(TILES_SOURCE, result) == std::error_code{});

    CHECK(fixture.readShader(TILES_SHADER).stages.size() == 1);
}

TEST_CASE("a pair beside a compute source of its name imports with its own two stages", "[editor][assets][shader][compute][os]") {
    ShaderImportFixture fixture{"shaderImportPairBesideCompute"};
    fixture.writeForward(FORWARD_TEXT);
    fixture.scratch.writeFile("project/assets/client/Shaders/Forward.comp.glsl", COMPUTE_TEXT);
    ShaderImportResult result;

    REQUIRE(fixture.importFile(FORWARD_SOURCE, result) == std::error_code{});

    const Shader shader = fixture.readShader(FORWARD_SHADER);
    CHECK(shader.stages.size() == 2);
    CHECK(shader.findStage(ShaderStage::Compute) == nullptr);
}

TEST_CASE("a re-import of a compute shader keeps its id and takes the source's new text", "[editor][assets][shader][compute][os]") {
    ShaderImportFixture fixture{"shaderReimportCompute"};
    fixture.scratch.writeFile("project/assets/client/Shaders/Tiles.comp.glsl", "// first\n");
    ShaderImportResult imported;
    REQUIRE(fixture.importFile(TILES_SOURCE, imported) == std::error_code{});
    const std::uint64_t idsDrawn = fixture.nextId;

    fixture.scratch.writeFile("project/assets/client/Shaders/Tiles.comp.glsl", "// second\n");
    ShaderImportResult result;

    REQUIRE(fixture.reimport(TILES_SHADER, result) == std::error_code{});

    const Shader shader = fixture.readShader(TILES_SHADER);
    CHECK(shader.id == ResourceId{FIRST_TEST_ID});
    REQUIRE(shader.stages.size() == 1);
    CHECK(stageIn(shader, ShaderStage::Compute).source == "// second\n");
    CHECK(fixture.nextId == idsDrawn);
    CHECK(fixture.shaderFileCount() == 1);
    REQUIRE(result.records.size() == 1);
    CHECK(result.records[0].path == TILES_SHADER);
}

static constexpr std::string_view ENGINE_CLIENT_FOLDER = "engine://assets/client";

static bool hasRecordAt(const ShaderImportResult& result, const std::string_view path) {
    return std::ranges::any_of(result.records, [path](const TechEngine::AssetRecord& record) {
        return record.path == path;
    });
}

TEST_CASE("importMissing creates one shader for each pair of stage sources under the folder, in subfolders too, and leaves other files alone", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderImportMissingCreates"};
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.vert.glsl", "void main() {\n}\n");
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.frag.glsl", "out vec4 color;\nvoid main() {\n}\n");
    fixture.scratch.writeFile("engine/assets/client/Shaders/Debug/Lines.vert.glsl", "void main() {\n}\n");
    fixture.scratch.writeFile("engine/assets/client/Shaders/Debug/Lines.frag.glsl", "void main() {\n}\n");
    fixture.scratch.writeFile("engine/assets/client/Shaders/Notes.txt", "not a shader\n");
    ShaderImportResult result;

    REQUIRE(fixture.importer().importMissing(ENGINE_CLIENT_FOLDER, {}, result) == std::error_code{});

    REQUIRE(result.records.size() == 2);
    CHECK(hasRecordAt(result, "engine://assets/client/Shaders/Forward.teshader"));
    CHECK(hasRecordAt(result, "engine://assets/client/Shaders/Debug/Lines.teshader"));
    CHECK(fixture.shaderFileCount() == 2);
    for (const TechEngine::AssetRecord& record: result.records) {
        const Shader shader = fixture.readShader(record.path);
        CHECK(record.id == shader.id);
        CHECK(record.typeTag == TechEngine::SHADER_TYPE_TAG);
        CHECK(record.side == Side::Client);
        CHECK(shader.stages.size() == 2);
    }
    const Shader forward = fixture.readShader("engine://assets/client/Shaders/Forward.teshader");
    CHECK(forward.importBlock.sourcePath == "assets/client/Shaders/Forward.vert.glsl");
    CHECK(stageIn(forward, ShaderStage::Fragment).source == "out vec4 color;\nvoid main() {\n}\n");
}

TEST_CASE("importMissing treats a .glsl with no stage in its name as an include and creates nothing for it", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderImportMissingIncludes"};
    fixture.scratch.writeFile("engine/assets/client/Shaders/ForwardCommon.glsl", "const float PI = 3.14159265;\n");
    fixture.scratch.writeFile("engine/assets/client/Shaders/Unused.glsl", "// nothing includes this\n");
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.vert.glsl", "#include \"ForwardCommon.glsl\"\nvoid main() {\n}\n");
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.frag.glsl", "#include \"ForwardCommon.glsl\"\nvoid main() {\n}\n");
    ShaderImportResult result;

    REQUIRE(fixture.importer().importMissing(ENGINE_CLIENT_FOLDER, {}, result) == std::error_code{});

    CHECK(result.records.size() == 1);
    CHECK_FALSE(fixture.exists("engine/assets/client/Shaders/ForwardCommon.teshader"));
    CHECK_FALSE(fixture.exists("engine/assets/client/Shaders/Unused.teshader"));
    const Shader forward = fixture.readShader("engine://assets/client/Shaders/Forward.teshader");
    CHECK(stageIn(forward, ShaderStage::Vertex).includePaths == std::vector<std::string>{"assets/client/Shaders/ForwardCommon.glsl"});
    CHECK(stageIn(forward, ShaderStage::Vertex).source == "const float PI = 3.14159265;\nvoid main() {\n}\n");
}

TEST_CASE("importMissing skips a stage source with no other stage beside it and still creates the others", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderImportMissingLone"};
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.vert.glsl", "void main() {\n}\n");
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.frag.glsl", "void main() {\n}\n");
    fixture.scratch.writeFile("engine/assets/client/Shaders/Sky.frag.glsl", "void main() {\n}\n");
    ShaderImportResult result;

    REQUIRE(fixture.importer().importMissing(ENGINE_CLIENT_FOLDER, {}, result) == std::error_code{});

    REQUIRE(result.records.size() == 1);
    CHECK(result.records[0].path == "engine://assets/client/Shaders/Forward.teshader");
    CHECK_FALSE(fixture.exists("engine/assets/client/Shaders/Sky.teshader"));
    CHECK(fixture.shaderFileCount() == 1);
}

TEST_CASE("importMissing creates no shader for stage sources a listed shader names, so a second run creates nothing", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderImportMissingNamed"};
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.vert.glsl", "void main() {\n}\n");
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.frag.glsl", "void main() {\n}\n");
    ShaderImportResult first;
    REQUIRE(fixture.importer().importMissing(ENGINE_CLIENT_FOLDER, {}, first) == std::error_code{});
    REQUIRE(first.records.size() == 1);
    const std::vector<std::string> shaderPaths{first.records[0].path};
    const std::vector<std::byte> forwardBefore = fixture.readBytes("engine://assets/client/Shaders/Forward.teshader");

    SECTION("every stage source is named") {
        ShaderImportResult second;

        REQUIRE(fixture.importer().importMissing(ENGINE_CLIENT_FOLDER, shaderPaths, second) == std::error_code{});

        CHECK(second.records.empty());
        CHECK(fixture.shaderFileCount() == 1);
        CHECK(fixture.readBytes("engine://assets/client/Shaders/Forward.teshader") == forwardBefore);
    }

    SECTION("a new pair beside a named one is the only shader created") {
        fixture.scratch.writeFile("engine/assets/client/Shaders/Sky.vert.glsl", "void main() {\n}\n");
        fixture.scratch.writeFile("engine/assets/client/Shaders/Sky.frag.glsl", "void main() {\n}\n");
        ShaderImportResult second;

        REQUIRE(fixture.importer().importMissing(ENGINE_CLIENT_FOLDER, shaderPaths, second) == std::error_code{});

        REQUIRE(second.records.size() == 1);
        CHECK(second.records[0].path == "engine://assets/client/Shaders/Sky.teshader");
        CHECK(fixture.shaderFileCount() == 2);
        CHECK(fixture.readBytes("engine://assets/client/Shaders/Forward.teshader") == forwardBefore);
    }
}

TEST_CASE("importMissing creates a shader for a compute source, and a second run creates nothing", "[editor][assets][shader][compute][engine][os]") {
    ShaderImportFixture fixture{"shaderImportMissingCompute"};
    fixture.scratch.writeFile("engine/assets/client/Shaders/Tiles.comp.glsl", COMPUTE_TEXT);
    ShaderImportResult first;

    REQUIRE(fixture.importer().importMissing(ENGINE_CLIENT_FOLDER, {}, first) == std::error_code{});

    REQUIRE(first.records.size() == 1);
    CHECK(first.records[0].path == "engine://assets/client/Shaders/Tiles.teshader");
    const Shader shader = fixture.readShader(first.records[0].path);
    REQUIRE(shader.stages.size() == 1);
    CHECK(stageIn(shader, ShaderStage::Compute).source == COMPUTE_TEXT);

    const std::vector<std::string> shaderPaths{first.records[0].path};
    ShaderImportResult second;
    REQUIRE(fixture.importer().importMissing(ENGINE_CLIENT_FOLDER, shaderPaths, second) == std::error_code{});
    CHECK(second.records.empty());
    CHECK(fixture.shaderFileCount() == 1);
}

TEST_CASE("importMissing logs and skips a compute source that shares a pair's name, and still creates the pair and the others", "[editor][assets][shader][compute][engine][os]") {
    const TechEngineTests::LogCaptureGuard logs;
    ShaderImportFixture fixture{"shaderImportMissingComputeNameTaken"};
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.comp.glsl", COMPUTE_TEXT);
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.vert.glsl", FORWARD_TEXT);
    fixture.scratch.writeFile("engine/assets/client/Shaders/Forward.frag.glsl", FRAGMENT_TEXT);
    fixture.scratch.writeFile("engine/assets/client/Shaders/Tiles.comp.glsl", COMPUTE_TEXT);
    ShaderImportResult result;

    REQUIRE(fixture.importer().importMissing(ENGINE_CLIENT_FOLDER, {}, result) == std::error_code{});

    REQUIRE(result.records.size() == 2);
    CHECK(hasRecordAt(result, "engine://assets/client/Shaders/Forward.teshader"));
    CHECK(hasRecordAt(result, "engine://assets/client/Shaders/Tiles.teshader"));
    CHECK(fixture.shaderFileCount() == 2);
    const Shader forward = fixture.readShader("engine://assets/client/Shaders/Forward.teshader");
    CHECK(forward.stages.size() == 2);
    CHECK(forward.findStage(ShaderStage::Compute) == nullptr);
    CHECK(logs.contains("engine://assets/client/Shaders/Forward.comp.glsl"));
}

TEST_CASE("importMissing on a folder with no stage source creates nothing", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderImportMissingEmpty"};
    fixture.scratch.writeFile("engine/assets/client/Shaders/ForwardCommon.glsl", "// common\n");
    ShaderImportResult result;

    REQUIRE(fixture.importer().importMissing(ENGINE_CLIENT_FOLDER, {}, result) == std::error_code{});

    CHECK(result.records.empty());
    CHECK(fixture.shaderFileCount() == 0);
}

static constexpr std::string_view ENGINE_SETTINGS_FILE = "engine/assets/client/Renderer.terenderer";
static constexpr std::string_view ENGINE_SETTINGS_PATH = "engine://assets/client/Renderer.terenderer";
static constexpr std::string_view ENGINE_SHADERS = "engine://assets/client/Shaders";
static constexpr ResourceId ENGINE_SETTINGS_ID{0x5e77000000000001};
static constexpr ResourceId ENGINE_FORWARD_ID{0x5e77000000000002};
static constexpr ResourceId ENGINE_SHAPE_ID{0x5e77000000000003};
static constexpr ResourceId ENGINE_GRID_ID{0x5e77000000000004};
static constexpr ResourceId ENGINE_FINAL_ID{0x5e77000000000005};
static constexpr ResourceId ENGINE_DFG_ID{0x5e77000000000006};
static constexpr ResourceId ENGINE_SKY_ID{0x5e77000000000007};
static constexpr ResourceId ENGINE_SKY_CUBE_ID{0x5e77000000000008};
static constexpr ResourceId ENGINE_SKY_PREFILTER_ID{0x5e77000000000009};
static constexpr ResourceId ENGINE_SKY_SH_ID{0x5e7700000000000a};
static constexpr ResourceId ENGINE_LIGHT_TILES_ID{0x5e7700000000000b};
static constexpr ResourceId ENGINE_INSTANCE_WORLDS_ID{0x5e7700000000000c};
static constexpr ResourceId STALE_SHADER_ID{0x5e77000000000099};

// path is under the shaders folder, with no extension.
static TechEngine::AssetRecord engineShaderRecord(const ResourceId id, const std::string_view path) {
    return TechEngine::AssetRecord{id, TechEngine::SHADER_TYPE_TAG, Side::Client, std::string(ENGINE_SHADERS) + "/" + std::string(path) + ".teshader"};
}

static void writeEngineSettings(const ShaderImportFixture& fixture, const TechEngine::RendererSettings& settings) {
    std::vector<std::byte> bytes;
    settings.write(bytes);
    TechEngineTests::writeBytes(fixture.scratch, ENGINE_SETTINGS_FILE, bytes);
}

static TechEngine::RendererSettings readEngineSettings(const ShaderImportFixture& fixture) {
    TechEngine::RendererSettings settings;
    REQUIRE(settings.read(fixture.readBytes(ENGINE_SETTINGS_PATH)) == std::error_code{});
    return settings;
}

TEST_CASE("refreshRendererSettings names each engine shader by its name and keeps the settings' id", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshNames"};
    TechEngine::RendererSettings empty;
    empty.id = ENGINE_SETTINGS_ID;
    writeEngineSettings(fixture, empty);
    const std::vector<TechEngine::AssetRecord> records{
        engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward"),
        engineShaderRecord(ENGINE_SHAPE_ID, "editor/Shape"),
        engineShaderRecord(ENGINE_GRID_ID, "editor/Grid"),
        engineShaderRecord(ENGINE_FINAL_ID, "image/Final"),
        engineShaderRecord(ENGINE_DFG_ID, "lighting/Dfg"),
        engineShaderRecord(ENGINE_SKY_ID, "sky/Sky"),
        engineShaderRecord(ENGINE_SKY_CUBE_ID, "sky/SkyCube"),
        engineShaderRecord(ENGINE_SKY_PREFILTER_ID, "sky/SkyPrefilter"),
        engineShaderRecord(ENGINE_SKY_SH_ID, "sky/SkySh"),
        engineShaderRecord(ENGINE_LIGHT_TILES_ID, "lighting/LightTiles"),
        engineShaderRecord(ENGINE_INSTANCE_WORLDS_ID, "forward/InstanceWorlds")};
    TechEngine::AssetRecord out;

    REQUIRE(fixture.importer().refreshRendererSettings(ENGINE_SETTINGS_PATH, ENGINE_SHADERS, records, out) == std::error_code{});

    const TechEngine::RendererSettings refreshed = readEngineSettings(fixture);
    CHECK(refreshed.id == ENGINE_SETTINGS_ID);
    CHECK(refreshed.forwardShader.id == ENGINE_FORWARD_ID);
    CHECK(refreshed.shapeShader.id == ENGINE_SHAPE_ID);
    CHECK(refreshed.gridShader.id == ENGINE_GRID_ID);
    CHECK(refreshed.finalShader.id == ENGINE_FINAL_ID);
    CHECK(refreshed.dfgShader.id == ENGINE_DFG_ID);
    CHECK(refreshed.skyShader.id == ENGINE_SKY_ID);
    CHECK(refreshed.skyCubeShader.id == ENGINE_SKY_CUBE_ID);
    CHECK(refreshed.skyPrefilterShader.id == ENGINE_SKY_PREFILTER_ID);
    CHECK(refreshed.skyShShader.id == ENGINE_SKY_SH_ID);
    CHECK(refreshed.lightTilesShader.id == ENGINE_LIGHT_TILES_ID);
    CHECK(refreshed.instanceWorldsShader.id == ENGINE_INSTANCE_WORLDS_ID);
    CHECK(out.id == ENGINE_SETTINGS_ID);
    CHECK(out.typeTag == TechEngine::RENDERER_SETTINGS_TYPE_TAG);
    CHECK(out.side == Side::Client);
    CHECK(out.path == ENGINE_SETTINGS_PATH);
}

TEST_CASE("refreshRendererSettings leaves a field null when its engine shader has no record, even if the file named one", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshMissing"};
    TechEngine::RendererSettings stale;
    stale.id = ENGINE_SETTINGS_ID;
    stale.shapeShader = TechEngine::AssetRef<Shader>{STALE_SHADER_ID, {}};
    writeEngineSettings(fixture, stale);
    const std::vector<TechEngine::AssetRecord> records{engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward")};
    TechEngine::AssetRecord out;

    REQUIRE(fixture.importer().refreshRendererSettings(ENGINE_SETTINGS_PATH, ENGINE_SHADERS, records, out) == std::error_code{});

    const TechEngine::RendererSettings refreshed = readEngineSettings(fixture);
    CHECK(refreshed.forwardShader.id == ENGINE_FORWARD_ID);
    CHECK(refreshed.shapeShader.id == ResourceId{});
}

TEST_CASE("refreshRendererSettings names a shader only at its field's subfolder, not one of the same name at the folder's root", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshSubfolder"};
    TechEngine::RendererSettings empty;
    empty.id = ENGINE_SETTINGS_ID;
    writeEngineSettings(fixture, empty);
    const std::vector<TechEngine::AssetRecord> records{engineShaderRecord(ENGINE_FORWARD_ID, "Forward"), engineShaderRecord(ENGINE_FINAL_ID, "image/Final")};
    TechEngine::AssetRecord out;

    REQUIRE(fixture.importer().refreshRendererSettings(ENGINE_SETTINGS_PATH, ENGINE_SHADERS, records, out) == std::error_code{});

    const TechEngine::RendererSettings refreshed = readEngineSettings(fixture);
    CHECK(refreshed.forwardShader.id == ResourceId{});
    CHECK(refreshed.finalShader.id == ENGINE_FINAL_ID);
}

TEST_CASE("refreshRendererSettings rewrites an older settings version at the current one and keeps its id", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshOlder"};
    std::vector<std::byte> older;
    TechEngine::Writer writer{older};
    writer.writeHeader(TechEngine::BlobKind{TechEngine::RENDERER_SETTINGS_KIND.magic, static_cast<std::uint16_t>(TechEngine::RENDERER_SETTINGS_KIND.version - 1)});
    writer.write(ENGINE_SETTINGS_ID.value());
    writer.write(ENGINE_FORWARD_ID.value());
    TechEngineTests::writeBytes(fixture.scratch, ENGINE_SETTINGS_FILE, older);
    const std::vector<TechEngine::AssetRecord> records{
        engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward"),
        engineShaderRecord(ENGINE_SHAPE_ID, "editor/Shape"),
        engineShaderRecord(ENGINE_GRID_ID, "editor/Grid"),
        engineShaderRecord(ENGINE_FINAL_ID, "image/Final"),
        engineShaderRecord(ENGINE_DFG_ID, "lighting/Dfg"),
        engineShaderRecord(ENGINE_SKY_ID, "sky/Sky"),
        engineShaderRecord(ENGINE_SKY_CUBE_ID, "sky/SkyCube"),
        engineShaderRecord(ENGINE_SKY_PREFILTER_ID, "sky/SkyPrefilter"),
        engineShaderRecord(ENGINE_SKY_SH_ID, "sky/SkySh"),
        engineShaderRecord(ENGINE_LIGHT_TILES_ID, "lighting/LightTiles"),
        engineShaderRecord(ENGINE_INSTANCE_WORLDS_ID, "forward/InstanceWorlds")};
    TechEngine::AssetRecord out;

    REQUIRE(fixture.importer().refreshRendererSettings(ENGINE_SETTINGS_PATH, ENGINE_SHADERS, records, out) == std::error_code{});

    const TechEngine::RendererSettings refreshed = readEngineSettings(fixture);
    CHECK(refreshed.id == ENGINE_SETTINGS_ID);
    CHECK(refreshed.forwardShader.id == ENGINE_FORWARD_ID);
    CHECK(refreshed.shapeShader.id == ENGINE_SHAPE_ID);
    CHECK(refreshed.gridShader.id == ENGINE_GRID_ID);
    CHECK(refreshed.finalShader.id == ENGINE_FINAL_ID);
    CHECK(refreshed.dfgShader.id == ENGINE_DFG_ID);
    CHECK(refreshed.skyShader.id == ENGINE_SKY_ID);
    CHECK(refreshed.skyCubeShader.id == ENGINE_SKY_CUBE_ID);
    CHECK(refreshed.skyPrefilterShader.id == ENGINE_SKY_PREFILTER_ID);
    CHECK(refreshed.skyShShader.id == ENGINE_SKY_SH_ID);
    CHECK(refreshed.lightTilesShader.id == ENGINE_LIGHT_TILES_ID);
    CHECK(refreshed.instanceWorldsShader.id == ENGINE_INSTANCE_WORLDS_ID);
    CHECK(refreshed.tonemap == TechEngine::Tonemap::PbrNeutral);
    CHECK(refreshed.antiAliasing == TechEngine::AntiAliasing::Msaa4x);
    CHECK(out.id == ENGINE_SETTINGS_ID);
}

TEST_CASE("refreshRendererSettings keeps the tonemap and the anti-aliasing a current settings file names", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshTonemap"};
    TechEngine::RendererSettings chosen;
    chosen.id = ENGINE_SETTINGS_ID;
    chosen.tonemap = TechEngine::Tonemap::AcesFitted;
    chosen.antiAliasing = TechEngine::AntiAliasing::Off;
    writeEngineSettings(fixture, chosen);
    const std::vector<TechEngine::AssetRecord> records{engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward"), engineShaderRecord(ENGINE_FINAL_ID, "image/Final")};
    TechEngine::AssetRecord out;

    REQUIRE(fixture.importer().refreshRendererSettings(ENGINE_SETTINGS_PATH, ENGINE_SHADERS, records, out) == std::error_code{});

    const TechEngine::RendererSettings refreshed = readEngineSettings(fixture);
    CHECK(refreshed.tonemap == TechEngine::Tonemap::AcesFitted);
    CHECK(refreshed.antiAliasing == TechEngine::AntiAliasing::Off);
    CHECK(refreshed.forwardShader.id == ENGINE_FORWARD_ID);
    CHECK(refreshed.finalShader.id == ENGINE_FINAL_ID);
}

// The file's shader count and the shaders after it, then ACES fitted and no anti-aliasing.
static std::vector<std::byte> settingsWithShaders(const std::vector<ResourceId>& shaders) {
    std::vector<std::byte> bytes;
    TechEngine::Writer writer{bytes};
    writer.writeHeader(TechEngine::RENDERER_SETTINGS_KIND);
    writer.write(ENGINE_SETTINGS_ID.value());
    writer.write(static_cast<std::uint32_t>(shaders.size()));
    for (const ResourceId shader: shaders) {
        writer.write(shader.value());
    }
    writer.write(static_cast<std::uint8_t>(TechEngine::Tonemap::AcesFitted));
    writer.write(static_cast<std::uint8_t>(TechEngine::AntiAliasing::Off));
    return bytes;
}

TEST_CASE("refreshRendererSettings fills the shaders a shorter settings file lacks and keeps its tonemap and anti-aliasing", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshFewer"};
    TechEngineTests::writeBytes(fixture.scratch, ENGINE_SETTINGS_FILE, settingsWithShaders({ENGINE_FORWARD_ID}));
    const std::vector<TechEngine::AssetRecord> records{engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward"), engineShaderRecord(ENGINE_SKY_SH_ID, "sky/SkySh")};
    TechEngine::AssetRecord out;

    REQUIRE(fixture.importer().refreshRendererSettings(ENGINE_SETTINGS_PATH, ENGINE_SHADERS, records, out) == std::error_code{});

    const TechEngine::RendererSettings refreshed = readEngineSettings(fixture);
    CHECK(refreshed.id == ENGINE_SETTINGS_ID);
    CHECK(refreshed.forwardShader.id == ENGINE_FORWARD_ID);
    CHECK(refreshed.skyShShader.id == ENGINE_SKY_SH_ID);
    CHECK(refreshed.tonemap == TechEngine::Tonemap::AcesFitted);
    CHECK(refreshed.antiAliasing == TechEngine::AntiAliasing::Off);
}

TEST_CASE("refreshRendererSettings refuses a file with more shaders than there are and leaves it as it was", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshMore"};
    const std::vector<std::byte> longer = settingsWithShaders(std::vector<ResourceId>(12, STALE_SHADER_ID));
    TechEngineTests::writeBytes(fixture.scratch, ENGINE_SETTINGS_FILE, longer);
    const std::vector<TechEngine::AssetRecord> records{engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward")};
    TechEngine::AssetRecord out;

    CHECK(fixture.importer().refreshRendererSettings(ENGINE_SETTINGS_PATH, ENGINE_SHADERS, records, out) == ReadError::Malformed);

    CHECK(fixture.readBytes(ENGINE_SETTINGS_PATH) == longer);
}

TEST_CASE("refreshRendererSettings does not write a file that already names each engine shader", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshUnchanged"};
    TechEngine::RendererSettings current;
    current.id = ENGINE_SETTINGS_ID;
    current.forwardShader = TechEngine::AssetRef<Shader>{ENGINE_FORWARD_ID, {}};
    current.shapeShader = TechEngine::AssetRef<Shader>{ENGINE_SHAPE_ID, {}};
    current.gridShader = TechEngine::AssetRef<Shader>{ENGINE_GRID_ID, {}};
    current.finalShader = TechEngine::AssetRef<Shader>{ENGINE_FINAL_ID, {}};
    current.dfgShader = TechEngine::AssetRef<Shader>{ENGINE_DFG_ID, {}};
    current.skyShader = TechEngine::AssetRef<Shader>{ENGINE_SKY_ID, {}};
    current.skyCubeShader = TechEngine::AssetRef<Shader>{ENGINE_SKY_CUBE_ID, {}};
    current.skyPrefilterShader = TechEngine::AssetRef<Shader>{ENGINE_SKY_PREFILTER_ID, {}};
    current.skyShShader = TechEngine::AssetRef<Shader>{ENGINE_SKY_SH_ID, {}};
    current.lightTilesShader = TechEngine::AssetRef<Shader>{ENGINE_LIGHT_TILES_ID, {}};
    current.instanceWorldsShader = TechEngine::AssetRef<Shader>{ENGINE_INSTANCE_WORLDS_ID, {}};
    current.tonemap = TechEngine::Tonemap::Reinhard;
    current.antiAliasing = TechEngine::AntiAliasing::Msaa2x;
    writeEngineSettings(fixture, current);
    const std::filesystem::path file = fixture.scratch.root() / ENGINE_SETTINGS_FILE;
    const std::filesystem::file_time_type past = std::filesystem::last_write_time(file) - std::chrono::hours(24);
    std::filesystem::last_write_time(file, past);
    const std::vector<TechEngine::AssetRecord> records{
        engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward"),
        engineShaderRecord(ENGINE_SHAPE_ID, "editor/Shape"),
        engineShaderRecord(ENGINE_GRID_ID, "editor/Grid"),
        engineShaderRecord(ENGINE_FINAL_ID, "image/Final"),
        engineShaderRecord(ENGINE_DFG_ID, "lighting/Dfg"),
        engineShaderRecord(ENGINE_SKY_ID, "sky/Sky"),
        engineShaderRecord(ENGINE_SKY_CUBE_ID, "sky/SkyCube"),
        engineShaderRecord(ENGINE_SKY_PREFILTER_ID, "sky/SkyPrefilter"),
        engineShaderRecord(ENGINE_SKY_SH_ID, "sky/SkySh"),
        engineShaderRecord(ENGINE_LIGHT_TILES_ID, "lighting/LightTiles"),
        engineShaderRecord(ENGINE_INSTANCE_WORLDS_ID, "forward/InstanceWorlds")};
    TechEngine::AssetRecord out;

    REQUIRE(fixture.importer().refreshRendererSettings(ENGINE_SETTINGS_PATH, ENGINE_SHADERS, records, out) == std::error_code{});

    CHECK(std::filesystem::last_write_time(file) == past);
    CHECK(out.id == ENGINE_SETTINGS_ID);
}

TEST_CASE("refreshRendererSettings returns the read error for a missing settings file and creates none", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshNoFile"};
    const std::vector<TechEngine::AssetRecord> records{engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward")};
    TechEngine::AssetRecord out;

    CHECK(fixture.importer().refreshRendererSettings(ENGINE_SETTINGS_PATH, ENGINE_SHADERS, records, out) == FileError::NotFound);

    CHECK_FALSE(fixture.exists(ENGINE_SETTINGS_FILE));
}

TEST_CASE("refreshRendererSettings refuses a file that is not renderer settings and leaves it as it was", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshWrongKind"};
    const std::vector<std::byte> texture = TechEngineTests::assetBytes(TechEngine::TEXTURE_KIND, ENGINE_SETTINGS_ID, "");
    TechEngineTests::writeBytes(fixture.scratch, ENGINE_SETTINGS_FILE, texture);
    const std::vector<TechEngine::AssetRecord> records{engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward")};
    TechEngine::AssetRecord out;

    CHECK(fixture.importer().refreshRendererSettings(ENGINE_SETTINGS_PATH, ENGINE_SHADERS, records, out) == ReadError::BadMagic);

    CHECK(fixture.readBytes(ENGINE_SETTINGS_PATH) == texture);
}

TEST_CASE("refreshRendererSettings refuses a file of the current version that does not parse and leaves it as it was", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshMalformed"};
    const std::vector<std::byte> broken = TechEngineTests::assetBytes(TechEngine::RENDERER_SETTINGS_KIND, ENGINE_SETTINGS_ID, "x");
    TechEngineTests::writeBytes(fixture.scratch, ENGINE_SETTINGS_FILE, broken);
    const std::vector<TechEngine::AssetRecord> records{engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward")};
    TechEngine::AssetRecord out;

    CHECK(fixture.importer().refreshRendererSettings(ENGINE_SETTINGS_PATH, ENGINE_SHADERS, records, out) != std::error_code{});

    CHECK(fixture.readBytes(ENGINE_SETTINGS_PATH) == broken);
}

TEST_CASE("refreshRendererSettings refuses a file of a newer version and leaves it as it was", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshNewer"};
    const TechEngine::BlobKind newerKind{TechEngine::RENDERER_SETTINGS_KIND.magic, static_cast<std::uint16_t>(TechEngine::RENDERER_SETTINGS_KIND.version + 1)};
    const std::vector<std::byte> newer = TechEngineTests::assetBytes(newerKind, ENGINE_SETTINGS_ID, "x");
    TechEngineTests::writeBytes(fixture.scratch, ENGINE_SETTINGS_FILE, newer);
    const std::vector<TechEngine::AssetRecord> records{engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward")};
    TechEngine::AssetRecord out;

    CHECK(fixture.importer().refreshRendererSettings(ENGINE_SETTINGS_PATH, ENGINE_SHADERS, records, out) != std::error_code{});

    CHECK(fixture.readBytes(ENGINE_SETTINGS_PATH) == newer);
}

TEST_CASE("refreshRendererSettings refuses a settings path with no mount name", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshNoAlias"};
    const std::vector<TechEngine::AssetRecord> records{engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward")};
    TechEngine::AssetRecord out;

    CHECK(fixture.importer().refreshRendererSettings("Renderer.terenderer", ENGINE_SHADERS, records, out) == FileError::InvalidPath);
}

TEST_CASE("refreshRendererSettings refuses a settings path under no side folder", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshNoSide"};
    const std::vector<TechEngine::AssetRecord> records{engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward")};
    TechEngine::AssetRecord out;

    CHECK(fixture.importer().refreshRendererSettings("engine://Renderer.terenderer", ENGINE_SHADERS, records, out) == ProjectError::SourceNotInAssets);
}

TEST_CASE("refreshRendererSettings refuses a settings file cut before its id and leaves it as it was", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshTruncated"};
    std::vector<std::byte> cut;
    TechEngine::Writer writer{cut};
    writer.writeHeader(TechEngine::RENDERER_SETTINGS_KIND);
    TechEngineTests::writeBytes(fixture.scratch, ENGINE_SETTINGS_FILE, cut);
    const std::vector<TechEngine::AssetRecord> records{engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward")};
    TechEngine::AssetRecord out;

    CHECK(fixture.importer().refreshRendererSettings(ENGINE_SETTINGS_PATH, ENGINE_SHADERS, records, out) == ReadError::Truncated);

    CHECK(fixture.readBytes(ENGINE_SETTINGS_PATH) == cut);
}

TEST_CASE("refreshRendererSettings refuses a settings file whose id is null and leaves it as it was", "[editor][assets][shader][engine][os]") {
    ShaderImportFixture fixture{"shaderRefreshNullId"};
    const std::vector<std::byte> nullId = TechEngineTests::assetBytes(TechEngine::RENDERER_SETTINGS_KIND, ResourceId{}, "");
    TechEngineTests::writeBytes(fixture.scratch, ENGINE_SETTINGS_FILE, nullId);
    const std::vector<TechEngine::AssetRecord> records{engineShaderRecord(ENGINE_FORWARD_ID, "forward/Forward")};
    TechEngine::AssetRecord out;

    CHECK(fixture.importer().refreshRendererSettings(ENGINE_SETTINGS_PATH, ENGINE_SHADERS, records, out) == ReadError::Malformed);

    CHECK(fixture.readBytes(ENGINE_SETTINGS_PATH) == nullId);
}
