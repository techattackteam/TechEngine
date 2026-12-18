#include <assets/import/ImportProgress.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

using TechEngine::ImportProgress;

struct ProgressRecorder {
    std::vector<std::string> lines;
    std::vector<float> fractions;
    bool goesOn = true;

    ImportProgress progress(const std::size_t stepCount) {
        return ImportProgress(stepCount, [this](std::string line, const float fraction) {
            lines.push_back(std::move(line));
            fractions.push_back(fraction);
            return goesOn;
        });
    }
};

TEST_CASE("a report returns whether the task goes on, and a progress that reports nothing always goes on", "[editor][assets][import][progress]") {
    ProgressRecorder recorder;
    ImportProgress progress = recorder.progress(TechEngine::MODEL_STEP_COUNT);
    progress.setItemCount(TechEngine::MODEL_ENCODE_STEP, 3);

    CHECK(progress.reportItem(TechEngine::MODEL_ENCODE_STEP, "Encoding", "wall_normal", 0));
    CHECK(progress.reportStep(TechEngine::MODEL_READ_STEP, "Reading", "Sponza.gltf", 0.5f));

    recorder.goesOn = false;
    CHECK_FALSE(progress.reportItem(TechEngine::MODEL_ENCODE_STEP, "Encoding", "wall_normal", 1));
    CHECK_FALSE(progress.reportStep(TechEngine::MODEL_READ_STEP, "Reading", "Sponza.gltf", 1.0f));
    CHECK(recorder.lines.size() == 4);

    CHECK(progress.reportItem(TechEngine::MODEL_STEP_COUNT, "Writing", "Sponza.temodel", 0));

    const ImportProgress silent;
    CHECK(silent.reportItem(TechEngine::MODEL_READ_STEP, "Reading", "Sponza.gltf", 0));
    CHECK(silent.reportStep(TechEngine::MODEL_READ_STEP, "Reading", "Sponza.gltf", 0.5f));
}

TEST_CASE("an item names its verb, its name and its place, with the bar where it starts", "[editor][assets][import][progress]") {
    ProgressRecorder recorder;
    ImportProgress progress = recorder.progress(TechEngine::MODEL_STEP_COUNT);
    progress.setItemCount(TechEngine::MODEL_ENCODE_STEP, 69);

    progress.reportItem(TechEngine::MODEL_ENCODE_STEP, "Encoding", "wall_normal", 11);
    progress.reportItem(TechEngine::MODEL_ENCODE_STEP, "Encoding", "wall_basecolor", 0);

    REQUIRE(recorder.lines.size() == 2);
    CHECK(recorder.lines[0] == "Encoding wall_normal (12 of 69)");
    CHECK(recorder.fractions[0] == Catch::Approx((2.0f + 11.0f / 69.0f) / 4.0f));
    CHECK(recorder.lines[1] == "Encoding wall_basecolor (1 of 69)");
    CHECK(recorder.fractions[1] == Catch::Approx(0.5f));
}

TEST_CASE("an item past its step's count counts itself, so the line never reads 13 of 12", "[editor][assets][import][progress]") {
    ProgressRecorder recorder;
    ImportProgress progress = recorder.progress(TechEngine::MODEL_STEP_COUNT);
    progress.setItemCount(TechEngine::MODEL_BAKE_STEP, 12);

    progress.reportItem(TechEngine::MODEL_BAKE_STEP, "Baking", "Arch", 12);
    progress.reportItem(TechEngine::MODEL_WRITE_STEP, "Writing", "Sponza.temodel", 0);

    REQUIRE(recorder.lines.size() == 2);
    CHECK(recorder.lines[0] == "Baking Arch (13 of 13)");
    CHECK(recorder.fractions[0] < 0.5f);
    CHECK(recorder.lines[1] == "Writing Sponza.temodel (1 of 1)");
    CHECK(recorder.fractions[1] == Catch::Approx(0.75f));
}

TEST_CASE("a step reports its verb and name, with its own fraction clamped inside the step", "[editor][assets][import][progress]") {
    ProgressRecorder recorder;
    const ImportProgress progress = recorder.progress(TechEngine::SKY_STEP_COUNT);

    progress.reportStep(TechEngine::SKY_DECODE_STEP, "Decoding", "Sky.hdr", 0.5f);
    progress.reportStep(TechEngine::SKY_ENCODE_STEP, "Encoding", "Sky.hdr", 2.0f);
    progress.reportStep(TechEngine::SKY_DECODE_STEP, "Decoding", "Sky.hdr", -1.0f);

    CHECK(recorder.lines == std::vector<std::string>{"Decoding Sky.hdr", "Encoding Sky.hdr", "Decoding Sky.hdr"});
    CHECK(recorder.fractions == std::vector<float>{0.25f, 1.0f, 0.0f});
}

TEST_CASE("a step the progress does not have, or a progress with no report, reports nothing", "[editor][assets][import][progress]") {
    ProgressRecorder recorder;
    ImportProgress progress = recorder.progress(TechEngine::SKY_STEP_COUNT);
    progress.setItemCount(TechEngine::MODEL_WRITE_STEP, 3);

    progress.reportItem(TechEngine::MODEL_WRITE_STEP, "Writing", "Sky.tetexture", 0);
    progress.reportStep(TechEngine::SKY_STEP_COUNT, "Encoding", "Sky.hdr", 0.0f);
    CHECK(recorder.lines.empty());

    ImportProgress silent;
    silent.setItemCount(TechEngine::MODEL_READ_STEP, 1);
    silent.reportItem(TechEngine::MODEL_READ_STEP, "Reading", "Sponza.gltf", 0);
    silent.reportStep(TechEngine::MODEL_READ_STEP, "Reading", "Sponza.gltf", 0.5f);
}
