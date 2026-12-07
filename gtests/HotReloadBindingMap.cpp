#include <gtest/gtest.h>

#include "glslang/Public/HotReloadBindingMap.h"
#include "glslang/Public/ResourceLimits.h"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace glslangtest {
namespace {

using glslang::HotReloadBindingInfo;
using glslang::HotReloadIssueKind;
using glslang::HotReloadProgramState;
using glslang::HotReloadReloadOptions;
using glslang::HotReloadReloadStatus;
using glslang::mapHotReloadBindings;

HotReloadBindingInfo makeBinding(const std::string& key, int binding,
                                 const std::string& typeSignature = "float", int set = 0)
{
    return HotReloadBindingInfo{key, set, binding, typeSignature};
}

constexpr ::EShMessages kTestMessages =
    static_cast<EShMessages>(EShMsgDefault | EShMsgSpvRules | EShMsgVulkanRules);

const char* const kOldVertexShader = R"GLSL(
#version 450
layout(binding = 0) uniform HotReloadUniforms {
    float hotReloadUniform;
} hotReloadBlock;
layout(location = 0) out vec4 hotReloadColor;

void main() {
    hotReloadColor = vec4(hotReloadBlock.hotReloadUniform);
    gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
}
)GLSL";

const char* const kNewVertexShader = R"GLSL(
#version 450
layout(binding = 2) uniform HotReloadUniforms {
    float hotReloadUniform;
} hotReloadBlock;
layout(location = 0) out vec4 hotReloadColor;

void main() {
    hotReloadColor = vec4(hotReloadBlock.hotReloadUniform);
    gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
}
)GLSL";

const char* const kBrokenVertexShader = R"GLSL(
#version 450
layout(binding = 0) uniform HotReloadUniforms {
    float hotReloadUniform;
} hotReloadBlock;
layout(location = 0) out vec4 hotReloadColor;

void main( {
    hotReloadColor = vec4(hotReloadBlock.hotReloadUniform);
    gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
}
)GLSL";

TEST(HotReloadBindingMapTest, MapsSemanticKeysAcrossChangedBindingPoints)
{
    const std::vector<HotReloadBindingInfo> oldBindings = {
        makeBinding("color", 0, "vec4"),
        makeBinding("roughness", 1, "float"),
        makeBinding("normal", 2, "vec3"),
    };
    const std::vector<HotReloadBindingInfo> newBindings = {
        makeBinding("color", 3, "vec4"),
        makeBinding("roughness", 2, "float"),
        makeBinding("normal", 1, "vec3"),
    };

    const glslang::HotReloadMappingResult result = mapHotReloadBindings(oldBindings, newBindings);

    ASSERT_EQ(result.mappingTable.size(), 3u);
    EXPECT_EQ(result.reusableCount(), 3u);
    EXPECT_TRUE(result.conflicts.empty());

    EXPECT_EQ(result.mappingTable[0].semanticKey, "color");
    EXPECT_EQ(result.mappingTable[0].oldBinding, 0);
    EXPECT_EQ(result.mappingTable[0].newBinding, 3);
    EXPECT_TRUE(result.mappingTable[0].reusable);
    EXPECT_EQ(result.mappingTable[0].issue, HotReloadIssueKind::None);

    EXPECT_EQ(result.mappingTable[1].semanticKey, "roughness");
    EXPECT_EQ(result.mappingTable[1].oldBinding, 1);
    EXPECT_EQ(result.mappingTable[1].newBinding, 2);
    EXPECT_TRUE(result.mappingTable[1].reusable);

    EXPECT_EQ(result.mappingTable[2].semanticKey, "normal");
    EXPECT_EQ(result.mappingTable[2].oldBinding, 2);
    EXPECT_EQ(result.mappingTable[2].newBinding, 1);
    EXPECT_TRUE(result.mappingTable[2].reusable);

    const std::string report = glslang::formatHotReloadReport(result);
    EXPECT_NE(report.find("key='color' old=0:0 new=0:3 reusable=true"), std::string::npos);
}

TEST(HotReloadBindingMapTest, BindingReorderingWithoutCollisionIsReusable)
{
    const std::vector<HotReloadBindingInfo> oldBindings = {
        makeBinding("a", 0),
        makeBinding("b", 1),
    };
    const std::vector<HotReloadBindingInfo> newBindings = {
        makeBinding("a", 1),
        makeBinding("b", 0),
    };

    const glslang::HotReloadMappingResult result = mapHotReloadBindings(oldBindings, newBindings);

    EXPECT_TRUE(result.mappingTable[0].reusable);
    EXPECT_TRUE(result.mappingTable[1].reusable);
    EXPECT_FALSE(result.hasBindingPointConflict());
}

TEST(HotReloadBindingMapTest, MissingSemanticKeyIsReportedAndNotReusable)
{
    const std::vector<HotReloadBindingInfo> oldBindings = {
        makeBinding("present", 0, "float"),
        makeBinding("removed", 1, "vec4"),
    };
    const std::vector<HotReloadBindingInfo> newBindings = {
        makeBinding("present", 4, "float"),
        makeBinding("added", 5, "vec2"),
    };

    const glslang::HotReloadMappingResult result = mapHotReloadBindings(oldBindings, newBindings);
    const glslang::HotReloadMappingRow* removed = result.findRow("removed");

    ASSERT_NE(removed, nullptr);
    EXPECT_EQ(removed->oldBinding, 1);
    EXPECT_EQ(removed->newBinding, -1);
    EXPECT_FALSE(removed->reusable);
    EXPECT_EQ(removed->issue, HotReloadIssueKind::SemanticKeyMissing);
    EXPECT_TRUE(result.hasIssue(HotReloadIssueKind::SemanticKeyMissing));

    ASSERT_EQ(result.addedBindings.size(), 1u);
    EXPECT_EQ(result.addedBindings[0].semanticKey, "added");
    EXPECT_EQ(result.addedBindings[0].binding, 5);
    EXPECT_TRUE(result.hasIssue(HotReloadIssueKind::SemanticKeyAdded));
    EXPECT_EQ(result.findRow("added"), nullptr);

    EXPECT_NE(glslang::formatHotReloadReport(result).find("key='removed'"), std::string::npos);
}

TEST(HotReloadBindingMapTest, SameSemanticKeyWithDifferentTypeIsNotReusable)
{
    const std::vector<HotReloadBindingInfo> oldBindings = {makeBinding("color", 0, "GL_FLOAT:1:float")};
    const std::vector<HotReloadBindingInfo> newBindings = {makeBinding("color", 0, "GL_FLOAT_VEC4:1:vec4")};

    const glslang::HotReloadMappingResult result = mapHotReloadBindings(oldBindings, newBindings);
    const glslang::HotReloadMappingRow* row = result.findRow("color");

    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->oldBinding, 0);
    EXPECT_EQ(row->newBinding, 0);
    EXPECT_FALSE(row->reusable);
    EXPECT_EQ(row->issue, HotReloadIssueKind::TypeMismatch);
    EXPECT_TRUE(result.hasIssue(HotReloadIssueKind::TypeMismatch));
    EXPECT_NE(row->message.find("GL_FLOAT:1:float"), std::string::npos);
    EXPECT_NE(row->message.find("GL_FLOAT_VEC4:1:vec4"), std::string::npos);
}

TEST(HotReloadBindingMapTest, BindingPointConflictIsReportedAndRollsBackByDefault)
{
    auto initial = std::make_unique<glslang::HotReloadCompiledProgram>();
    initial->bindings = {
        makeBinding("a", 0, "float"),
        makeBinding("b", 1, "float"),
    };
    HotReloadProgramState state(std::move(initial));

    auto conflictingCandidate = std::make_unique<glslang::HotReloadCompiledProgram>();
    conflictingCandidate->bindings = {
        makeBinding("a", 2, "float"),
        makeBinding("b", 2, "float"),
    };
    const glslang::HotReloadCompiledProgram* oldActive = state.activeGeneration();

    const glslang::HotReloadReloadOutcome outcome = state.reload(
        [&](std::string&) { return std::move(conflictingCandidate); }, HotReloadReloadOptions{});

    EXPECT_TRUE(outcome.compileSucceeded);
    EXPECT_FALSE(outcome.committed);
    EXPECT_TRUE(outcome.rolledBack);
    EXPECT_EQ(outcome.status, HotReloadReloadStatus::RolledBack);
    EXPECT_TRUE(outcome.mapping.hasBindingPointConflict());
    EXPECT_EQ(outcome.mapping.conflicts.size(), 2u);
    EXPECT_EQ(state.activeGeneration(), oldActive);
    ASSERT_EQ(state.activeBindings().size(), 2u);
    EXPECT_EQ(state.activeBindings()[0].binding, 0);
    EXPECT_EQ(state.activeBindings()[1].binding, 1);

    const std::string report = glslang::formatHotReloadReport(outcome.mapping);
    EXPECT_NE(report.find("BindingPointConflict"), std::string::npos);
    EXPECT_NE(report.find("key='a'"), std::string::npos);
    EXPECT_NE(report.find("key='b'"), std::string::npos);
}

TEST(HotReloadBindingMapTest, BindingConflictCanBeReportedWithoutTransactionRollback)
{
    auto initial = std::make_unique<glslang::HotReloadCompiledProgram>();
    initial->bindings = {makeBinding("a", 0, "float")};
    HotReloadProgramState state(std::move(initial));

    HotReloadReloadOptions options;
    options.retainOldProgramOnBindingConflict = false;

    auto candidate = std::make_unique<glslang::HotReloadCompiledProgram>();
    candidate->bindings = {
        makeBinding("a", 1, "float"),
        makeBinding("b", 1, "float"),
    };

    const glslang::HotReloadReloadOutcome outcome =
        state.reload([&](std::string&) { return std::move(candidate); }, options);

    EXPECT_TRUE(outcome.committed);
    EXPECT_FALSE(outcome.rolledBack);
    EXPECT_EQ(outcome.status, HotReloadReloadStatus::Committed);
    EXPECT_TRUE(outcome.mapping.hasBindingPointConflict());
    ASSERT_EQ(state.activeBindings().size(), 2u);
}

TEST(HotReloadBindingMapTest, CompileFailureRetainsPreviousProgram)
{
    std::string initialLog;
    auto initialProgram = glslang::CompileHotReloadProgram(
        ::EShLangVertex, kOldVertexShader, *GetDefaultResources(), kTestMessages, 450, &initialLog);
    ASSERT_NE(initialProgram, nullptr) << initialLog;

    HotReloadProgramState state(std::move(initialProgram));
    ASSERT_EQ(state.activeBindings().size(), 1u);
    EXPECT_EQ(state.activeBindings()[0].semanticKey, "HotReloadUniforms.hotReloadUniform");
    EXPECT_EQ(state.activeBindings()[0].binding, 0);
    const glslang::HotReloadCompiledProgram* oldActive = state.activeGeneration();

    std::string compileLog;
    const glslang::HotReloadReloadOutcome outcome = state.reload(
        [&](std::string& factoryLog) {
            auto candidate = glslang::CompileHotReloadProgram(
                ::EShLangVertex, kBrokenVertexShader, *GetDefaultResources(), kTestMessages, 450,
                &compileLog);
            factoryLog = compileLog;
            return candidate;
        },
        HotReloadReloadOptions{});

    EXPECT_FALSE(outcome.compileSucceeded);
    EXPECT_FALSE(outcome.committed);
    EXPECT_TRUE(outcome.rolledBack);
    EXPECT_EQ(outcome.status, HotReloadReloadStatus::CompileFailed);
    EXPECT_FALSE(compileLog.empty());
    EXPECT_EQ(state.activeGeneration(), oldActive);
    EXPECT_EQ(state.activeBindings().size(), 1u);
    EXPECT_EQ(state.activeBindings()[0].binding, 0);
}

TEST(HotReloadBindingMapTest, RealGlslangReloadMapsReflectedBindings)
{
    std::string initialLog;
    auto initialProgram = glslang::CompileHotReloadProgram(
        ::EShLangVertex, kOldVertexShader, *GetDefaultResources(), kTestMessages, 450, &initialLog);
    ASSERT_NE(initialProgram, nullptr) << initialLog;

    HotReloadProgramState state(std::move(initialProgram));
    std::string reloadLog;
    const glslang::HotReloadReloadOutcome outcome = glslang::ReloadHotReloadProgramFromSource(
        state, ::EShLangVertex, kNewVertexShader, *GetDefaultResources(), kTestMessages, 450,
        HotReloadReloadOptions{}, &reloadLog);

    EXPECT_TRUE(outcome.compileSucceeded) << reloadLog;
    EXPECT_TRUE(outcome.committed) << glslang::formatHotReloadReport(outcome.mapping);
    EXPECT_EQ(outcome.status, HotReloadReloadStatus::Committed);

    const glslang::HotReloadMappingRow* row =
        outcome.mapping.findRow("HotReloadUniforms.hotReloadUniform");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->oldBinding, 0);
    EXPECT_EQ(row->newBinding, 2);
    EXPECT_TRUE(row->reusable);
    EXPECT_TRUE(outcome.mapping.conflicts.empty());
    EXPECT_EQ(state.activeBindings().size(), 1u);
    EXPECT_EQ(state.activeBindings()[0].binding, 2);
    EXPECT_NE(state.activeGeneration()->program, nullptr);
}

TEST(HotReloadBindingMapTest, Maps1000UniformsWithinFiveMilliseconds)
{
    constexpr int kUniformCount = 1000;
    std::vector<HotReloadBindingInfo> oldBindings;
    std::vector<HotReloadBindingInfo> newBindings;
    oldBindings.reserve(kUniformCount);
    newBindings.reserve(kUniformCount);

    for (int index = 0; index < kUniformCount; ++index) {
        const std::string key = "semantic_uniform_" + std::to_string(index);
        oldBindings.push_back(makeBinding(key, index, "vec4"));
        newBindings.push_back(makeBinding(key, kUniformCount - 1 - index, "vec4"));
    }

    glslang::HotReloadMappingResult result = mapHotReloadBindings(oldBindings, newBindings);
    double bestTimeMs = result.mappingTimeMs;

    for (int repetition = 0; repetition < 4; ++repetition) {
        result = mapHotReloadBindings(oldBindings, newBindings);
        bestTimeMs = std::min(bestTimeMs, result.mappingTimeMs);
    }

    ASSERT_EQ(result.mappingTable.size(), static_cast<std::size_t>(kUniformCount));
    EXPECT_EQ(result.reusableCount(), static_cast<std::size_t>(kUniformCount));
    EXPECT_TRUE(result.conflicts.empty());
    EXPECT_LT(bestTimeMs, 5.0);

    std::cout << "Hot reload mapping of 1000 uniforms took best " << bestTimeMs << " ms\n";
}

} // namespace
} // namespace glslangtest
