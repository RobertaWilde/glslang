#ifndef GLSLANG_PUBLIC_HOTRELOADBINDINGMAP_H
#define GLSLANG_PUBLIC_HOTRELOADBINDINGMAP_H

#include "../Include/visibility.h"
#include "ShaderLang.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace glslang {

enum class HotReloadIssueKind {
    None = 0,
    SemanticKeyMissing,
    SemanticKeyAdded,
    TypeMismatch,
    BindingPointConflict,
    DuplicateSemanticKey,
    InvalidBindingPoint,
};

GLSLANG_EXPORT const char* HotReloadIssueKindName(HotReloadIssueKind issue);

struct GLSLANG_EXPORT HotReloadBindingInfo {
    std::string semanticKey;
    int set = 0;
    int binding = -1;
    std::string typeSignature;
};

struct GLSLANG_EXPORT HotReloadMappingRow {
    std::string semanticKey;
    int oldSet = 0;
    int oldBinding = -1;
    int newSet = 0;
    int newBinding = -1;
    bool reusable = false;
    HotReloadIssueKind issue = HotReloadIssueKind::None;
    std::string message;
};

struct GLSLANG_EXPORT HotReloadConflictReport {
    HotReloadIssueKind issue = HotReloadIssueKind::None;
    std::string semanticKey;
    int set = 0;
    int oldBinding = -1;
    int newBinding = -1;
    std::string message;
};

struct GLSLANG_EXPORT HotReloadMappingResult {
    std::vector<HotReloadMappingRow> mappingTable;
    std::vector<HotReloadBindingInfo> addedBindings;
    std::vector<HotReloadConflictReport> conflicts;
    double mappingTimeMs = 0.0;

    const HotReloadMappingRow* findRow(const std::string& semanticKey) const;
    bool hasIssue(HotReloadIssueKind issue) const;
    bool hasBindingPointConflict() const;
    std::size_t reusableCount() const;
};

GLSLANG_EXPORT HotReloadMappingResult mapHotReloadBindings(
    const std::vector<HotReloadBindingInfo>& oldBindings,
    const std::vector<HotReloadBindingInfo>& newBindings);

GLSLANG_EXPORT std::string formatHotReloadReport(const HotReloadMappingResult& result);

GLSLANG_EXPORT std::string MakeHotReloadTypeSignature(const TObjectReflection& reflection);

GLSLANG_EXPORT std::vector<HotReloadBindingInfo> ExtractHotReloadBindings(const TProgram& program);

struct GLSLANG_EXPORT HotReloadCompiledProgram {
    std::unique_ptr<TShader> shader;
    std::unique_ptr<TProgram> program;
    std::vector<HotReloadBindingInfo> bindings;
    std::string infoLog;
};

GLSLANG_EXPORT std::unique_ptr<HotReloadCompiledProgram> CompileHotReloadProgram(
    EShLanguage stage,
    const std::string& source,
    const TBuiltInResource& resources,
    EShMessages messages,
    int defaultVersion = 450,
    std::string* infoLog = nullptr);

struct GLSLANG_EXPORT HotReloadReloadOptions {
    bool retainOldProgramOnMissingKey = false;
    bool retainOldProgramOnTypeMismatch = false;
    bool retainOldProgramOnBindingConflict = true;
    bool retainOldProgramOnStructuralError = true;
};

enum class HotReloadReloadStatus {
    NoActiveProgram,
    CompileFailed,
    Committed,
    RolledBack,
};

struct GLSLANG_EXPORT HotReloadReloadOutcome {
    bool compileSucceeded = false;
    bool committed = false;
    bool rolledBack = false;
    HotReloadReloadStatus status = HotReloadReloadStatus::NoActiveProgram;
    HotReloadMappingResult mapping;
    std::string compileLog;
};

using HotReloadCandidateFactory =
    std::function<std::unique_ptr<HotReloadCompiledProgram>(std::string& infoLog)>;

class GLSLANG_EXPORT HotReloadProgramState {
public:
    HotReloadProgramState();
    explicit HotReloadProgramState(std::unique_ptr<HotReloadCompiledProgram> initialProgram);
    ~HotReloadProgramState();

    bool adopt(std::unique_ptr<HotReloadCompiledProgram> generation);
    HotReloadReloadOutcome reload(const HotReloadCandidateFactory& candidateFactory,
                                  const HotReloadReloadOptions& options = {});

    const HotReloadCompiledProgram* activeGeneration() const;
    const std::vector<HotReloadBindingInfo>& activeBindings() const;
    const HotReloadMappingResult& lastMapping() const;

private:
    std::unique_ptr<HotReloadCompiledProgram> activeGeneration_;
    HotReloadMappingResult lastMapping_;
};

GLSLANG_EXPORT HotReloadReloadOutcome ReloadHotReloadProgramFromSource(
    HotReloadProgramState& state,
    EShLanguage stage,
    const std::string& source,
    const TBuiltInResource& resources,
    EShMessages messages,
    int defaultVersion = 450,
    const HotReloadReloadOptions& options = {},
    std::string* compileLog = nullptr);

} // namespace glslang

#endif
