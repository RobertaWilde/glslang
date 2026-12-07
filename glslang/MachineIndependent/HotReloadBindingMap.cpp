#include "../Public/HotReloadBindingMap.h"

#include "../Include/Types.h"

#include <chrono>
#include <cstdint>
#include <sstream>
#include <unordered_map>
#include <utility>

namespace glslang {

namespace {

std::uint64_t bindingPointKey(int set, int binding)
{
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(set)) << 32) |
           static_cast<std::uint32_t>(binding);
}

void addConflict(HotReloadMappingResult& result, HotReloadIssueKind issue, const std::string& semanticKey,
                 int set, int oldBinding, int newBinding, std::string message)
{
    result.conflicts.push_back(
        HotReloadConflictReport{issue, semanticKey, set, oldBinding, newBinding, std::move(message)});
}

} // namespace

const char* HotReloadIssueKindName(HotReloadIssueKind issue)
{
    switch (issue) {
    case HotReloadIssueKind::None:
        return "None";
    case HotReloadIssueKind::SemanticKeyMissing:
        return "SemanticKeyMissing";
    case HotReloadIssueKind::SemanticKeyAdded:
        return "SemanticKeyAdded";
    case HotReloadIssueKind::TypeMismatch:
        return "TypeMismatch";
    case HotReloadIssueKind::BindingPointConflict:
        return "BindingPointConflict";
    case HotReloadIssueKind::DuplicateSemanticKey:
        return "DuplicateSemanticKey";
    case HotReloadIssueKind::InvalidBindingPoint:
        return "InvalidBindingPoint";
    }
    return "Unknown";
}

const HotReloadMappingRow* HotReloadMappingResult::findRow(const std::string& semanticKey) const
{
    for (const HotReloadMappingRow& row : mappingTable) {
        if (row.semanticKey == semanticKey)
            return &row;
    }
    return nullptr;
}

bool HotReloadMappingResult::hasIssue(HotReloadIssueKind issue) const
{
    for (const HotReloadConflictReport& conflict : conflicts) {
        if (conflict.issue == issue)
            return true;
    }
    return false;
}

bool HotReloadMappingResult::hasBindingPointConflict() const
{
    return hasIssue(HotReloadIssueKind::BindingPointConflict);
}

std::size_t HotReloadMappingResult::reusableCount() const
{
    std::size_t count = 0;
    for (const HotReloadMappingRow& row : mappingTable) {
        if (row.reusable)
            ++count;
    }
    return count;
}

HotReloadMappingResult mapHotReloadBindings(const std::vector<HotReloadBindingInfo>& oldBindings,
                                            const std::vector<HotReloadBindingInfo>& newBindings)
{
    const auto startTime = std::chrono::steady_clock::now();

    HotReloadMappingResult result;
    result.mappingTable.reserve(oldBindings.size() + newBindings.size());

    std::unordered_map<std::string, std::size_t> oldKeyToIndex;
    std::unordered_map<std::string, std::size_t> newKeyToIndex;
    oldKeyToIndex.reserve(oldBindings.size() * 2 + 1);
    newKeyToIndex.reserve(newBindings.size() * 2 + 1);

    for (std::size_t index = 0; index < oldBindings.size(); ++index) {
        const HotReloadBindingInfo& binding = oldBindings[index];
        if (binding.semanticKey.empty()) {
            addConflict(result, HotReloadIssueKind::InvalidBindingPoint, binding.semanticKey, binding.set,
                        binding.binding, -1, "old binding has an empty semantic key");
        }

        auto insertResult = oldKeyToIndex.emplace(binding.semanticKey, index);
        if (!insertResult.second) {
            addConflict(result, HotReloadIssueKind::DuplicateSemanticKey, binding.semanticKey, binding.set,
                        binding.binding, -1,
                        "duplicate semantic key in old binding snapshot; first entry is used for mapping");
        }
    }

    for (std::size_t index = 0; index < newBindings.size(); ++index) {
        const HotReloadBindingInfo& binding = newBindings[index];
        if (binding.semanticKey.empty()) {
            addConflict(result, HotReloadIssueKind::InvalidBindingPoint, binding.semanticKey, binding.set, -1,
                        binding.binding, "new binding has an empty semantic key");
        }

        auto insertResult = newKeyToIndex.emplace(binding.semanticKey, index);
        if (!insertResult.second) {
            addConflict(result, HotReloadIssueKind::DuplicateSemanticKey, binding.semanticKey, binding.set, -1,
                        binding.binding,
                        "duplicate semantic key in new binding snapshot; first entry is used for mapping");
        }
    }

    for (const HotReloadBindingInfo& oldBinding : oldBindings) {
        HotReloadMappingRow row;
        row.semanticKey = oldBinding.semanticKey;
        row.oldSet = oldBinding.set;
        row.oldBinding = oldBinding.binding;

        const auto newIndex = newKeyToIndex.find(oldBinding.semanticKey);
        if (newIndex == newKeyToIndex.end()) {
            row.issue = HotReloadIssueKind::SemanticKeyMissing;
            row.message = "semantic key is absent from the reloaded shader";
            addConflict(result, row.issue, row.semanticKey, row.oldSet, row.oldBinding, -1, row.message);
            result.mappingTable.push_back(std::move(row));
            continue;
        }

        const HotReloadBindingInfo& newBinding = newBindings[newIndex->second];
        row.newSet = newBinding.set;
        row.newBinding = newBinding.binding;

        if (oldBinding.set < 0 || oldBinding.binding < 0 || newBinding.set < 0 || newBinding.binding < 0) {
            row.issue = HotReloadIssueKind::InvalidBindingPoint;
            row.message = "semantic key has an invalid old or new binding point";
            addConflict(result, row.issue, row.semanticKey, row.newSet, row.oldBinding, row.newBinding, row.message);
        } else if (oldBinding.typeSignature != newBinding.typeSignature) {
            row.issue = HotReloadIssueKind::TypeMismatch;
            row.message = "type signature changed from '" + oldBinding.typeSignature + "' to '" +
                          newBinding.typeSignature + "'";
            addConflict(result, row.issue, row.semanticKey, row.newSet, row.oldBinding, row.newBinding,
                        row.message);
        } else {
            row.reusable = true;
        }

        result.mappingTable.push_back(std::move(row));
    }

    for (const HotReloadBindingInfo& newBinding : newBindings) {
        if (oldKeyToIndex.find(newBinding.semanticKey) != oldKeyToIndex.end())
            continue;

        result.addedBindings.push_back(newBinding);
        addConflict(result, HotReloadIssueKind::SemanticKeyAdded, newBinding.semanticKey, newBinding.set, -1,
                    newBinding.binding, "semantic key was added by the reloaded shader");
    }

    std::unordered_map<std::uint64_t, std::vector<std::size_t>> newPointOwners;
    newPointOwners.reserve(newBindings.size() * 2 + 1);
    for (std::size_t index = 0; index < newBindings.size(); ++index) {
        const HotReloadBindingInfo& binding = newBindings[index];
        if (binding.set >= 0 && binding.binding >= 0)
            newPointOwners[bindingPointKey(binding.set, binding.binding)].push_back(index);
    }

    for (const auto& pointOwner : newPointOwners) {
        const std::vector<std::size_t>& owners = pointOwner.second;
        if (owners.size() < 2)
            continue;

        const HotReloadBindingInfo& first = newBindings[owners.front()];
        std::string ownerKeys;
        for (std::size_t ownerIndex : owners) {
            if (!ownerKeys.empty())
                ownerKeys += ", ";
            ownerKeys += newBindings[ownerIndex].semanticKey;
        }

        const std::string message = "new binding point " + std::to_string(first.set) + ":" +
                                    std::to_string(first.binding) + " is shared by semantic keys: " + ownerKeys;

        for (std::size_t ownerIndex : owners) {
            const HotReloadBindingInfo& owner = newBindings[ownerIndex];
            addConflict(result, HotReloadIssueKind::BindingPointConflict, owner.semanticKey, owner.set, -1,
                        owner.binding, message);

            for (HotReloadMappingRow& row : result.mappingTable) {
                if (row.semanticKey != owner.semanticKey || row.newSet != owner.set ||
                    row.newBinding != owner.binding)
                    continue;
                row.reusable = false;
                if (row.issue == HotReloadIssueKind::None) {
                    row.issue = HotReloadIssueKind::BindingPointConflict;
                    row.message = message;
                }
            }
        }
    }

    std::unordered_map<std::string, std::size_t> tableKeyCounts;
    tableKeyCounts.reserve(result.mappingTable.size() * 2 + 1);
    for (const HotReloadMappingRow& row : result.mappingTable)
        ++tableKeyCounts[row.semanticKey];

    for (HotReloadMappingRow& row : result.mappingTable) {
        if (tableKeyCounts[row.semanticKey] <= 1)
            continue;
        row.reusable = false;
        if (row.issue == HotReloadIssueKind::None)
            row.issue = HotReloadIssueKind::DuplicateSemanticKey;
    }

    const auto finishTime = std::chrono::steady_clock::now();
    result.mappingTimeMs =
        std::chrono::duration<double, std::milli>(finishTime - startTime).count();
    return result;
}

std::string formatHotReloadReport(const HotReloadMappingResult& result)
{
    std::ostringstream output;
    output << "Hot reload binding mapping: " << result.mappingTable.size() << " row(s), "
           << result.conflicts.size() << " report(s), " << result.mappingTimeMs << " ms\n";

    for (const HotReloadMappingRow& row : result.mappingTable) {
        output << "  " << HotReloadIssueKindName(row.issue) << " key='" << row.semanticKey << "' old="
               << row.oldSet << ":" << row.oldBinding << " new=" << row.newSet << ":" << row.newBinding
               << " reusable=" << (row.reusable ? "true" : "false");
        if (!row.message.empty())
            output << " - " << row.message;
        output << '\n';
    }

    if (!result.conflicts.empty()) {
        output << "Conflicts:\n";
        for (const HotReloadConflictReport& conflict : result.conflicts) {
            output << "  [" << HotReloadIssueKindName(conflict.issue) << "] key='" << conflict.semanticKey
                   << "' point=" << conflict.set << ":" << conflict.newBinding << " - " << conflict.message
                   << '\n';
        }
    }

    return output.str();
}

std::string MakeHotReloadTypeSignature(const TObjectReflection& reflection)
{
    std::string signature;
    signature += std::to_string(reflection.glDefineType);
    signature += ':';
    signature += std::to_string(reflection.size);
    signature += ':';

    const TType* type = reflection.getType();
    if (type != nullptr) {
        signature += type->getCompleteString(false, false, false, true).c_str();
        signature += ':';
        if (type->getArraySizes() != nullptr) {
            for (int dimension = 0; dimension < type->getArraySizes()->getNumDims(); ++dimension) {
                if (dimension != 0)
                    signature += ',';
                signature += std::to_string(type->getArraySizes()->getDimSize(dimension));
            }
        }
    }

    return signature;
}

std::vector<HotReloadBindingInfo> ExtractHotReloadBindings(const TProgram& program)
{
    std::vector<HotReloadBindingInfo> bindings;
    bindings.reserve(static_cast<std::size_t>(program.getNumUniformVariables()));

    for (int index = 0; index < program.getNumUniformVariables(); ++index) {
        const TObjectReflection& uniform = program.getUniform(index);
        if (uniform.name.empty())
            continue;

        HotReloadBindingInfo binding;
        binding.semanticKey = uniform.name;
        binding.typeSignature = MakeHotReloadTypeSignature(uniform);
        binding.binding = uniform.getBinding();

        const TType* type = uniform.getType();
        if (type != nullptr && type->getQualifier().hasSet())
            binding.set = type->getQualifier().layoutSet;

        if (binding.binding < 0 && uniform.index >= 0 && uniform.index < program.getNumUniformBlocks()) {
            const TObjectReflection& block = program.getUniformBlock(uniform.index);
            binding.binding = block.getBinding();
            const TType* blockType = block.getType();
            if (blockType != nullptr && blockType->getQualifier().hasSet())
                binding.set = blockType->getQualifier().layoutSet;
        }

        bindings.push_back(std::move(binding));
    }

    return bindings;
}

std::unique_ptr<HotReloadCompiledProgram> CompileHotReloadProgram(
    EShLanguage stage, const std::string& source, const TBuiltInResource& resources, EShMessages messages,
    int defaultVersion, std::string* infoLog)
{
    auto generation = std::make_unique<HotReloadCompiledProgram>();
    generation->shader = std::make_unique<TShader>(stage);

    const char* sourceText = source.data();
    const int sourceLength = static_cast<int>(source.size());
    generation->shader->setStringsWithLengths(&sourceText, &sourceLength, 1);

    if (!generation->shader->parse(&resources, defaultVersion, false, messages)) {
        generation->infoLog = generation->shader->getInfoLog();
        if (infoLog != nullptr)
            *infoLog = generation->infoLog;
        return nullptr;
    }

    generation->program = std::make_unique<TProgram>();
    generation->program->addShader(generation->shader.get());

    if (!generation->program->link(messages) || !generation->program->buildReflection(EShReflectionDefault)) {
        generation->infoLog = generation->program->getInfoLog();
        if (infoLog != nullptr)
            *infoLog = generation->infoLog;
        return nullptr;
    }

    generation->bindings = ExtractHotReloadBindings(*generation->program);
    generation->infoLog = generation->program->getInfoLog();
    if (infoLog != nullptr)
        *infoLog = generation->infoLog;

    return generation;
}

HotReloadProgramState::HotReloadProgramState() = default;

HotReloadProgramState::HotReloadProgramState(std::unique_ptr<HotReloadCompiledProgram> initialProgram)
    : activeGeneration_(std::move(initialProgram))
{
}

HotReloadProgramState::~HotReloadProgramState() = default;

bool HotReloadProgramState::adopt(std::unique_ptr<HotReloadCompiledProgram> generation)
{
    if (generation == nullptr)
        return false;
    activeGeneration_ = std::move(generation);
    lastMapping_ = HotReloadMappingResult{};
    return true;
}

HotReloadReloadOutcome HotReloadProgramState::reload(const HotReloadCandidateFactory& candidateFactory,
                                                     const HotReloadReloadOptions& options)
{
    HotReloadReloadOutcome outcome;

    if (activeGeneration_ == nullptr) {
        outcome.status = HotReloadReloadStatus::NoActiveProgram;
        return outcome;
    }

    if (!candidateFactory) {
        outcome.status = HotReloadReloadStatus::CompileFailed;
        outcome.rolledBack = true;
        return outcome;
    }

    std::string factoryLog;
    std::unique_ptr<HotReloadCompiledProgram> candidate = candidateFactory(factoryLog);
    outcome.compileLog = std::move(factoryLog);

    if (candidate == nullptr) {
        outcome.status = HotReloadReloadStatus::CompileFailed;
        outcome.rolledBack = true;
        return outcome;
    }

    outcome.compileSucceeded = true;
    outcome.mapping = mapHotReloadBindings(activeGeneration_->bindings, candidate->bindings);
    lastMapping_ = outcome.mapping;

    bool retainOldProgram = false;
    for (const HotReloadConflictReport& conflict : outcome.mapping.conflicts) {
        switch (conflict.issue) {
        case HotReloadIssueKind::SemanticKeyMissing:
            retainOldProgram |= options.retainOldProgramOnMissingKey;
            break;
        case HotReloadIssueKind::SemanticKeyAdded:
            break;
        case HotReloadIssueKind::TypeMismatch:
            retainOldProgram |= options.retainOldProgramOnTypeMismatch;
            break;
        case HotReloadIssueKind::BindingPointConflict:
            retainOldProgram |= options.retainOldProgramOnBindingConflict;
            break;
        case HotReloadIssueKind::DuplicateSemanticKey:
        case HotReloadIssueKind::InvalidBindingPoint:
            retainOldProgram |= options.retainOldProgramOnStructuralError;
            break;
        case HotReloadIssueKind::None:
            break;
        }
    }

    if (retainOldProgram) {
        outcome.status = HotReloadReloadStatus::RolledBack;
        outcome.rolledBack = true;
        return outcome;
    }

    activeGeneration_ = std::move(candidate);
    outcome.committed = true;
    outcome.status = HotReloadReloadStatus::Committed;
    return outcome;
}

const HotReloadCompiledProgram* HotReloadProgramState::activeGeneration() const
{
    return activeGeneration_.get();
}

const std::vector<HotReloadBindingInfo>& HotReloadProgramState::activeBindings() const
{
    static const std::vector<HotReloadBindingInfo> emptyBindings;
    return activeGeneration_ ? activeGeneration_->bindings : emptyBindings;
}

const HotReloadMappingResult& HotReloadProgramState::lastMapping() const
{
    return lastMapping_;
}

HotReloadReloadOutcome ReloadHotReloadProgramFromSource(
    HotReloadProgramState& state, EShLanguage stage, const std::string& source,
    const TBuiltInResource& resources, EShMessages messages, int defaultVersion,
    const HotReloadReloadOptions& options, std::string* compileLog)
{
    std::string log;
    std::unique_ptr<HotReloadCompiledProgram> candidate =
        CompileHotReloadProgram(stage, source, resources, messages, defaultVersion, &log);

    HotReloadReloadOutcome outcome = state.reload(
        [&](std::string& factoryLog) {
            factoryLog = log;
            return std::move(candidate);
        },
        options);

    if (compileLog != nullptr)
        *compileLog = std::move(log);
    return outcome;
}

} // namespace glslang
