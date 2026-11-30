#include "renderer/WaterShaderTransformer.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <new>
#include <optional>
#include <utility>

namespace effects_10_5::renderer
{
    namespace
    {
        constexpr std::size_t kDxbcChecksumOffset = 4;
        constexpr std::size_t kDxbcPayloadOffset = 20;
        constexpr std::size_t kDxbcSizeOffset = 24;
        constexpr std::size_t kDxbcChunkCountOffset = 28;
        constexpr std::size_t kDxbcChunkOffsetsOffset = 32;

        constexpr std::uint32_t kOpcodeDclResource = 0x58;
        constexpr std::uint32_t kOpcodeDclConstantBuffer = 0x59;
        constexpr std::uint32_t kOpcodeDclSampler = 0x5A;
        constexpr std::uint32_t kOpcodeDclInput = 0x5F;
        constexpr std::uint32_t kOpcodeDclOutputSiv = 0x67;
        constexpr std::uint32_t kOpcodeDclTemps = 0x68;
        constexpr std::uint32_t kOpcodeRet = 0x3E;
        constexpr std::uint32_t kOpcodeDp3 = 0x10;

        constexpr std::uint32_t kOperandTemporary = 0;
        constexpr std::uint32_t kOperandInput = 1;
        constexpr std::uint32_t kOperandOutput = 2;
        constexpr std::uint32_t kOperandSampler = 6;
        constexpr std::uint32_t kOperandResource = 7;
        constexpr std::uint32_t kOperandConstantBuffer = 8;

        constexpr std::uint32_t kCloseWaterOriginalSize = 8228;
        constexpr std::uint64_t kCloseWaterOriginalChecksumLow =
            0x00B124E8E6317B53ULL;
        constexpr std::uint64_t kCloseWaterOriginalChecksumHigh =
            0xF27F3D6104F357A5ULL;
        constexpr std::uint32_t kFarWaterOriginalSize = 3948;
        constexpr std::uint64_t kFarWaterOriginalChecksumLow =
            0x7057B9787C6F9966ULL;
        constexpr std::uint64_t kFarWaterOriginalChecksumHigh =
            0xF7C238CF08E8A8C6ULL;

        struct DxbcChunk final
        {
            std::array<std::byte, 4> tag{};
            std::vector<std::byte> payload;
        };

        struct DxbcContainer final
        {
            std::uint32_t version{};
            std::vector<DxbcChunk> chunks;
            std::size_t shaderChunk{};
        };

        struct InstructionRange final
        {
            std::size_t start{};
            std::size_t end{};
        };

        struct Operand final
        {
            std::size_t start{};
            std::size_t end{};
            std::uint32_t type{};
            std::vector<std::optional<std::uint32_t>> indices;
            std::vector<Operand> relativeOperands;
        };

        struct PatchTemplate final
        {
            bool cameraDeclaration{};
            bool sceneColorDeclaration{};
            bool sceneDepthDeclaration{};
            bool sceneSamplerDeclaration{};
            bool waterSettingsDeclaration{};
            bool worldRadianceDeclaration{};
            bool worldSamplerDeclaration{};
            std::vector<std::uint32_t> sceneColorDeclarationWords;
            std::vector<std::uint32_t> sceneDepthDeclarationWords;
            std::vector<std::uint32_t> sceneSamplerDeclarationWords;
            std::vector<std::uint32_t> waterSettingsDeclarationWords;
            std::vector<std::uint32_t> worldRadianceDeclarationWords;
            std::vector<std::uint32_t> worldSamplerDeclarationWords;
            std::uint32_t temporaryCount{};
            std::vector<std::vector<std::uint32_t>> body;
        };

        struct RegisterSource final
        {
            std::uint32_t type{};
            std::uint32_t index{};
        };

        struct WaterPatchContract final
        {
            std::uint32_t originalSize{};
            std::uint64_t checksumLow{};
            std::uint64_t checksumHigh{};
            std::size_t originalWordCount{};
            std::size_t sampleInsertionWord{};
            std::size_t blendInsertionWord{};
            std::uint32_t sampleInsertionOpcode{};
            std::uint32_t blendInsertionOpcode{};
            std::uint32_t originalTemporaryCount{};
            std::uint32_t correctedReflectionTemporary{};
            std::uint32_t scratchTemporary{};
            std::span<const RegisterSource> sampleInputs;
            std::span<const RegisterSource> blendInputs;
            bool injectSceneDeclarations{};
        };

        constexpr std::array closeSampleInputs{
            RegisterSource{ kOperandTemporary, 3U },
            RegisterSource{ kOperandTemporary, 1U },
            RegisterSource{ kOperandInput, 6U },
            RegisterSource{ kOperandInput, 1U },
        };
        constexpr std::array closeBlendInputs{
            RegisterSource{ kOperandTemporary, 4U },
            RegisterSource{ kOperandTemporary, 11U },
        };
        constexpr std::array farSampleInputs{
            RegisterSource{ kOperandTemporary, 0U },
            RegisterSource{ kOperandInput, 0U },
            RegisterSource{ kOperandInput, 3U },
            RegisterSource{ kOperandInput, 4U },
        };
        constexpr std::array farBlendInputs{
            RegisterSource{ kOperandTemporary, 2U },
            RegisterSource{ kOperandTemporary, 5U },
        };

        constexpr WaterPatchContract closeWaterContract{
            kCloseWaterOriginalSize,
            kCloseWaterOriginalChecksumLow,
            kCloseWaterOriginalChecksumHigh,
            1958U,
            942U,
            1120U,
            kOpcodeDp3,
            0x00U,
            11U,
            11U,
            12U,
            closeSampleInputs,
            closeBlendInputs,
            false,
        };
        constexpr WaterPatchContract farWaterContract{
            kFarWaterOriginalSize,
            kFarWaterOriginalChecksumLow,
            kFarWaterOriginalChecksumHigh,
            900U,
            167U,
            530U,
            0x36U,
            0x00U,
            5U,
            5U,
            6U,
            farSampleInputs,
            farBlendInputs,
            false,
        };

        [[nodiscard]] std::uint32_t readU32(
            const std::span<const std::byte> data,
            const std::size_t offset) noexcept
        {
            std::uint32_t value{};
            if (offset + sizeof(value) <= data.size()) {
                std::memcpy(&value, data.data() + offset, sizeof(value));
            }
            return value;
        }

        [[nodiscard]] std::uint64_t readU64(
            const std::span<const std::byte> data,
            const std::size_t offset) noexcept
        {
            std::uint64_t value{};
            if (offset + sizeof(value) <= data.size()) {
                std::memcpy(&value, data.data() + offset, sizeof(value));
            }
            return value;
        }

        void writeU32(
            std::vector<std::byte>& data,
            const std::size_t offset,
            const std::uint32_t value)
        {
            std::memcpy(data.data() + offset, &value, sizeof(value));
        }

        [[nodiscard]] bool hasTag(
            const DxbcChunk& chunk,
            const char (&tag)[5]) noexcept
        {
            return std::memcmp(chunk.tag.data(), tag, 4) == 0;
        }

        [[nodiscard]] bool parseContainer(
            const std::span<const std::byte> data,
            DxbcContainer& result)
        {
            result = {};
            if (data.size() < kDxbcChunkOffsetsOffset ||
                std::memcmp(data.data(), "DXBC", 4) != 0 ||
                readU32(data, kDxbcSizeOffset) != data.size()) {
                return false;
            }
            result.version = readU32(data, kDxbcPayloadOffset);
            const auto chunkCount = readU32(data, kDxbcChunkCountOffset);
            const auto headerSize = kDxbcChunkOffsetsOffset +
                static_cast<std::size_t>(chunkCount) * sizeof(std::uint32_t);
            if (chunkCount == 0 || headerSize > data.size()) {
                return false;
            }

            result.chunks.reserve(chunkCount);
            std::optional<std::size_t> shaderChunk;
            std::vector<std::pair<std::size_t, std::size_t>> occupied;
            occupied.reserve(chunkCount);
            for (std::uint32_t index = 0; index < chunkCount; ++index) {
                const auto offset = readU32(
                    data,
                    kDxbcChunkOffsetsOffset +
                        static_cast<std::size_t>(index) *
                            sizeof(std::uint32_t));
                if (offset < headerSize || offset + 8U > data.size()) {
                    return false;
                }
                const auto size = readU32(data, offset + 4U);
                const auto end = static_cast<std::size_t>(offset) + 8U + size;
                if (end > data.size()) {
                    return false;
                }
                DxbcChunk chunk{};
                std::memcpy(chunk.tag.data(), data.data() + offset, 4);
                chunk.payload.assign(
                    data.begin() + offset + 8U,
                    data.begin() + end);
                result.chunks.push_back(std::move(chunk));
                occupied.emplace_back(offset, end);
                const auto& stored = result.chunks.back();
                if (hasTag(stored, "SHEX") || hasTag(stored, "SHDR")) {
                    if (shaderChunk) {
                        return false;
                    }
                    shaderChunk = index;
                }
            }
            std::ranges::sort(occupied);
            for (std::size_t index = 1; index < occupied.size(); ++index) {
                if (occupied[index].first < occupied[index - 1].second) {
                    return false;
                }
            }
            if (!shaderChunk) {
                return false;
            }
            result.shaderChunk = *shaderChunk;
            return true;
        }

        [[nodiscard]] bool shaderWords(
            const DxbcContainer& container,
            std::vector<std::uint32_t>& words)
        {
            const auto& payload = container.chunks[container.shaderChunk].payload;
            if (payload.size() < 8U || payload.size() % 4U != 0) {
                return false;
            }
            words.resize(payload.size() / 4U);
            std::memcpy(words.data(), payload.data(), payload.size());
            return words.size() >= 2U && words[1] == words.size();
        }

        [[nodiscard]] bool instructionRanges(
            const std::span<const std::uint32_t> words,
            std::vector<InstructionRange>& result)
        {
            result.clear();
            if (words.size() < 2U || words[1] != words.size()) {
                return false;
            }
            auto cursor = std::size_t{ 2 };
            while (cursor < words.size()) {
                const auto length = (words[cursor] >> 24U) & 0x7FU;
                if (length == 0 || cursor + length > words.size()) {
                    return false;
                }
                result.push_back({ cursor, cursor + length });
                cursor += length;
            }
            return cursor == words.size();
        }

        [[nodiscard]] bool parseOperand(
            const std::span<const std::uint32_t> words,
            const std::size_t start,
            const std::size_t end,
            Operand& result)
        {
            if (start >= end) {
                return false;
            }
            result = {};
            result.start = start;
            result.type = (words[start] >> 12U) & 0xFFU;
            const auto componentCount = words[start] & 0x3U;
            const auto indexDimension = (words[start] >> 20U) & 0x3U;
            auto cursor = start + 1U;

            auto extended = (words[start] & 0x80000000U) != 0;
            while (extended) {
                if (cursor >= end) {
                    return false;
                }
                extended = (words[cursor] & 0x80000000U) != 0;
                ++cursor;
            }

            if (result.type == 4U) {
                if (indexDimension != 0) {
                    return false;
                }
                if (componentCount == 1U) {
                    ++cursor;
                } else if (componentCount == 2U) {
                    cursor += 4U;
                } else if (componentCount == 3U) {
                    if (cursor >= end) {
                        return false;
                    }
                    cursor += 1U + words[cursor];
                }
                if (cursor > end) {
                    return false;
                }
                result.end = cursor;
                return true;
            }

            result.indices.reserve(indexDimension);
            for (std::uint32_t dimension = 0;
                 dimension < indexDimension;
                 ++dimension) {
                const auto representation =
                    (words[start] >> (22U + dimension * 3U)) & 0x7U;
                if (representation == 0U) {
                    if (cursor >= end) {
                        return false;
                    }
                    result.indices.emplace_back(words[cursor]);
                    ++cursor;
                } else if (representation == 1U) {
                    if (cursor + 2U > end) {
                        return false;
                    }
                    result.indices.emplace_back(std::nullopt);
                    cursor += 2U;
                } else if (representation == 2U) {
                    Operand relative{};
                    if (!parseOperand(words, cursor, end, relative)) {
                        return false;
                    }
                    result.indices.emplace_back(std::nullopt);
                    cursor = relative.end;
                    result.relativeOperands.push_back(std::move(relative));
                } else if (representation == 3U || representation == 4U) {
                    const auto immediateWords =
                        representation == 3U ? 1U : 2U;
                    if (cursor + immediateWords > end) {
                        return false;
                    }
                    cursor += immediateWords;
                    Operand relative{};
                    if (!parseOperand(words, cursor, end, relative)) {
                        return false;
                    }
                    result.indices.emplace_back(std::nullopt);
                    cursor = relative.end;
                    result.relativeOperands.push_back(std::move(relative));
                } else {
                    return false;
                }
            }
            result.end = cursor;
            return true;
        }

        [[nodiscard]] bool instructionOperands(
            const std::span<const std::uint32_t> instruction,
            std::vector<Operand>& result)
        {
            result.clear();
            if (instruction.empty()) {
                return false;
            }
            auto cursor = std::size_t{ 1 };
            auto extended = (instruction[0] & 0x80000000U) != 0;
            while (extended) {
                if (cursor >= instruction.size()) {
                    return false;
                }
                extended = (instruction[cursor] & 0x80000000U) != 0;
                ++cursor;
            }
            while (cursor < instruction.size()) {
                Operand operand{};
                if (!parseOperand(
                        instruction,
                        cursor,
                        instruction.size(),
                        operand) ||
                    operand.end <= cursor) {
                    return false;
                }
                result.push_back(std::move(operand));
                cursor = result.back().end;
            }
            return cursor == instruction.size();
        }

        [[nodiscard]] std::optional<std::uint32_t> registerIndex(
            const Operand& operand) noexcept
        {
            if (operand.indices.size() != 1U || !operand.indices[0]) {
                return std::nullopt;
            }
            return *operand.indices[0];
        }

        [[nodiscard]] std::optional<std::pair<std::uint32_t, std::uint32_t>>
            constantBufferRegister(const Operand& operand) noexcept
        {
            if (operand.type != kOperandConstantBuffer ||
                operand.indices.size() != 2U ||
                !operand.indices[0] || !operand.indices[1]) {
                return std::nullopt;
            }
            return std::pair{ *operand.indices[0], *operand.indices[1] };
        }

        [[nodiscard]] std::vector<std::uint32_t> replaceWithRegister(
            const std::span<const std::uint32_t> instruction,
            const Operand& operand,
            const RegisterSource source)
        {
            auto token = instruction[operand.start];
            token &= ~(0xFFU << 12U);
            token |= source.type << 12U;
            token &= ~(0x3U << 20U);
            token |= 1U << 20U;
            token &= ~(0x3FU << 22U);

            auto extensionEnd = operand.start + 1U;
            auto extended = (instruction[operand.start] & 0x80000000U) != 0;
            while (extended) {
                extended =
                    (instruction[extensionEnd] & 0x80000000U) != 0;
                ++extensionEnd;
            }
            std::vector<std::uint32_t> result;
            result.reserve(extensionEnd - operand.start + 1U);
            result.push_back(token);
            result.insert(
                result.end(),
                instruction.begin() + operand.start + 1U,
                instruction.begin() + extensionEnd);
            result.push_back(source.index);
            return result;
        }

        [[nodiscard]] bool remapTemplateInstruction(
            const std::span<const std::uint32_t> instruction,
            const std::span<const RegisterSource> inputRegisters,
            const std::uint32_t outputRegister,
            const std::uint32_t scratchRegister,
            const std::uint32_t templateTemporaryCount,
            std::vector<std::uint32_t>& remapped)
        {
            std::vector<Operand> operands;
            if (!instructionOperands(instruction, operands)) {
                return false;
            }
            struct Replacement final
            {
                std::size_t start{};
                std::size_t end{};
                std::vector<std::uint32_t> words;
            };
            std::vector<Replacement> replacements;
            const auto collectReplacement =
                [&](this const auto& collect,
                    const Operand& operand) -> bool {
                const auto index = registerIndex(operand);
                std::optional<RegisterSource> target;
                if (operand.type == kOperandTemporary && index &&
                    *index < templateTemporaryCount) {
                    target = RegisterSource{
                        kOperandTemporary,
                        scratchRegister + *index,
                    };
                } else if (operand.type == kOperandInput && index &&
                    *index < inputRegisters.size()) {
                    target = inputRegisters[*index];
                } else if (operand.type == kOperandInput) {
                    return false;
                } else if (operand.type == kOperandOutput && index &&
                    *index == 0U) {
                    target = RegisterSource{
                        kOperandTemporary,
                        outputRegister,
                    };
                }
                if (target) {
                    replacements.push_back({
                        operand.start,
                        operand.end,
                        replaceWithRegister(
                            instruction,
                            operand,
                            *target),
                    });
                    return true;
                }
                for (const auto& relative : operand.relativeOperands) {
                    if (!collect(relative)) {
                        return false;
                    }
                }
                return true;
            };
            for (const auto& operand : operands) {
                if (!collectReplacement(operand)) {
                    return false;
                }
            }
            std::ranges::sort(
                replacements,
                {},
                &Replacement::start);
            remapped.clear();
            auto cursor = std::size_t{};
            for (const auto& replacement : replacements) {
                if (replacement.start < cursor) {
                    return false;
                }
                remapped.insert(
                    remapped.end(),
                    instruction.begin() + cursor,
                    instruction.begin() + replacement.start);
                remapped.insert(
                    remapped.end(),
                    replacement.words.begin(),
                    replacement.words.end());
                cursor = replacement.end;
            }
            remapped.insert(
                remapped.end(),
                instruction.begin() + cursor,
                instruction.end());
            if (remapped.empty() || remapped.size() > 0x7FU) {
                return false;
            }
            remapped[0] = (remapped[0] & ~(0x7FU << 24U)) |
                (static_cast<std::uint32_t>(remapped.size()) << 24U);
            return true;
        }

        [[nodiscard]] bool extractTemplate(
            const std::span<const std::byte> data,
            const bool requireResourceDeclarations,
            PatchTemplate& result)
        {
            result = {};
            DxbcContainer container;
            std::vector<std::uint32_t> words;
            std::vector<InstructionRange> ranges;
            if (!parseContainer(data, container) ||
                !shaderWords(container, words) ||
                !instructionRanges(words, ranges)) {
                return false;
            }
            auto body = false;
            for (const auto range : ranges) {
                const std::span instruction{
                    words.data() + range.start,
                    range.end - range.start };
                const auto opcode = instruction[0] & 0x7FFU;
                std::vector<Operand> operands;
                if (!instructionOperands(instruction, operands)) {
                    return false;
                }
                if (opcode == kOpcodeDclConstantBuffer &&
                    operands.size() == 1U &&
                    constantBufferRegister(operands[0]) ==
                        std::pair<std::uint32_t, std::uint32_t>{ 12U, 61U }) {
                    result.cameraDeclaration = true;
                } else if (opcode == kOpcodeDclConstantBuffer &&
                    operands.size() == 1U &&
                    constantBufferRegister(operands[0]) ==
                        std::pair<std::uint32_t, std::uint32_t>{ 13U, 1U }) {
                    result.waterSettingsDeclaration = true;
                    result.waterSettingsDeclarationWords.assign(
                        instruction.begin(), instruction.end());
                } else if (opcode == kOpcodeDclSampler &&
                    operands.size() == 1U &&
                    operands[0].type == kOperandSampler &&
                    registerIndex(operands[0]) == 1U) {
                    result.sceneSamplerDeclaration = true;
                    result.sceneSamplerDeclarationWords.assign(
                        instruction.begin(), instruction.end());
                } else if (opcode == kOpcodeDclSampler &&
                    operands.size() == 1U &&
                    operands[0].type == kOperandSampler &&
                    registerIndex(operands[0]) == 3U) {
                    result.worldSamplerDeclaration = true;
                    result.worldSamplerDeclarationWords.assign(
                        instruction.begin(), instruction.end());
                } else if (opcode == kOpcodeDclResource &&
                    !operands.empty() &&
                    operands[0].type == kOperandResource &&
                    registerIndex(operands[0]) == 1U) {
                    result.sceneColorDeclaration = true;
                    result.sceneColorDeclarationWords.assign(
                        instruction.begin(), instruction.end());
                } else if (opcode == kOpcodeDclResource &&
                    !operands.empty() &&
                    operands[0].type == kOperandResource &&
                    registerIndex(operands[0]) == 7U) {
                    result.sceneDepthDeclaration = true;
                    result.sceneDepthDeclarationWords.assign(
                        instruction.begin(), instruction.end());
                } else if (opcode == kOpcodeDclResource &&
                    !operands.empty() &&
                    operands[0].type == kOperandResource &&
                    registerIndex(operands[0]) == 3U) {
                    result.worldRadianceDeclaration = true;
                    result.worldRadianceDeclarationWords.assign(
                        instruction.begin(), instruction.end());
                } else if (opcode == kOpcodeDclTemps) {
                    if (instruction.size() != 2U || body) {
                        return false;
                    }
                    result.temporaryCount = instruction[1];
                    body = true;
                } else if (opcode < kOpcodeDclInput ||
                           opcode > kOpcodeDclOutputSiv) {
                    if (!body) {
                        body = std::ranges::any_of(
                            operands,
                            [](const Operand& operand) noexcept {
                                return operand.type == kOperandOutput;
                            });
                    }
                    if (body && opcode != kOpcodeRet) {
                        result.body.emplace_back(
                            instruction.begin(), instruction.end());
                    }
                }
            }
            const auto declarationsReady = !requireResourceDeclarations ||
                (result.cameraDeclaration &&
                 result.sceneColorDeclaration &&
                 result.sceneDepthDeclaration &&
                 result.sceneSamplerDeclaration &&
                 result.waterSettingsDeclaration &&
                 result.worldRadianceDeclaration &&
                 result.worldSamplerDeclaration);
            return declarationsReady && !result.body.empty();
        }

        [[nodiscard]] std::uint32_t rotateLeft(
            const std::uint32_t value,
            const std::uint32_t count) noexcept
        {
            return std::rotl(value, static_cast<int>(count));
        }

        void checksumTransform(
            std::array<std::uint32_t, 4>& state,
            const std::span<const std::byte, 64> block) noexcept
        {
            static constexpr std::array rotations{
                7U,12U,17U,22U,7U,12U,17U,22U,7U,12U,17U,22U,7U,12U,17U,22U,
                5U,9U,14U,20U,5U,9U,14U,20U,5U,9U,14U,20U,5U,9U,14U,20U,
                4U,11U,16U,23U,4U,11U,16U,23U,4U,11U,16U,23U,4U,11U,16U,23U,
                6U,10U,15U,21U,6U,10U,15U,21U,6U,10U,15U,21U,6U,10U,15U,21U,
            };
            static constexpr std::array constants{
                0xD76AA478U,0xE8C7B756U,0x242070DBU,0xC1BDCEEEU,
                0xF57C0FAFU,0x4787C62AU,0xA8304613U,0xFD469501U,
                0x698098D8U,0x8B44F7AFU,0xFFFF5BB1U,0x895CD7BEU,
                0x6B901122U,0xFD987193U,0xA679438EU,0x49B40821U,
                0xF61E2562U,0xC040B340U,0x265E5A51U,0xE9B6C7AAU,
                0xD62F105DU,0x02441453U,0xD8A1E681U,0xE7D3FBC8U,
                0x21E1CDE6U,0xC33707D6U,0xF4D50D87U,0x455A14EDU,
                0xA9E3E905U,0xFCEFA3F8U,0x676F02D9U,0x8D2A4C8AU,
                0xFFFA3942U,0x8771F681U,0x6D9D6122U,0xFDE5380CU,
                0xA4BEEA44U,0x4BDECFA9U,0xF6BB4B60U,0xBEBFBC70U,
                0x289B7EC6U,0xEAA127FAU,0xD4EF3085U,0x04881D05U,
                0xD9D4D039U,0xE6DB99E5U,0x1FA27CF8U,0xC4AC5665U,
                0xF4292244U,0x432AFF97U,0xAB9423A7U,0xFC93A039U,
                0x655B59C3U,0x8F0CCC92U,0xFFEFF47DU,0x85845DD1U,
                0x6FA87E4FU,0xFE2CE6E0U,0xA3014314U,0x4E0811A1U,
                0xF7537E82U,0xBD3AF235U,0x2AD7D2BBU,0xEB86D391U,
            };
            std::array<std::uint32_t, 16> words{};
            std::memcpy(words.data(), block.data(), block.size());
            auto [a, b, c, d] = state;
            for (std::uint32_t index = 0; index < 64U; ++index) {
                std::uint32_t function{};
                std::uint32_t wordIndex{};
                if (index < 16U) {
                    function = (b & c) | (~b & d);
                    wordIndex = index;
                } else if (index < 32U) {
                    function = (d & b) | (~d & c);
                    wordIndex = (5U * index + 1U) % 16U;
                } else if (index < 48U) {
                    function = b ^ c ^ d;
                    wordIndex = (3U * index + 5U) % 16U;
                } else {
                    function = c ^ (b | ~d);
                    wordIndex = (7U * index) % 16U;
                }
                const auto previousD = d;
                d = c;
                c = b;
                const auto value = a + function + constants[index] +
                    words[wordIndex];
                b += rotateLeft(value, rotations[index]);
                a = previousD;
            }
            state[0] += a;
            state[1] += b;
            state[2] += c;
            state[3] += d;
        }

        [[nodiscard]] std::array<std::byte, 16> computeChecksum(
            const std::span<const std::byte> payload) noexcept
        {
            std::array<std::uint32_t, 4> state{
                0x67452301U,
                0xEFCDAB89U,
                0x98BADCFEU,
                0x10325476U,
            };
            const auto completeBlocks = payload.size() / 64U;
            for (std::size_t index = 0; index < completeBlocks; ++index) {
                checksumTransform(
                    state,
                    std::span<const std::byte, 64>{
                        payload.data() + index * 64U,
                        64U });
            }
            const auto remainder = payload.subspan(completeBlocks * 64U);
            std::array<std::byte, 64> finalBlock{};
            if (remainder.size() < 56U) {
                const auto bitLength = static_cast<std::uint32_t>(
                    payload.size() * 8U);
                std::memcpy(finalBlock.data(), &bitLength, sizeof(bitLength));
                std::memcpy(
                    finalBlock.data() + 4U,
                    remainder.data(),
                    remainder.size());
                finalBlock[4U + remainder.size()] = std::byte{ 0x80 };
            } else {
                std::memcpy(
                    finalBlock.data(),
                    remainder.data(),
                    remainder.size());
                finalBlock[remainder.size()] = std::byte{ 0x80 };
                checksumTransform(state, finalBlock);
                finalBlock.fill(std::byte{});
                const auto bitLength = static_cast<std::uint32_t>(
                    payload.size() * 8U);
                std::memcpy(finalBlock.data(), &bitLength, sizeof(bitLength));
            }
            const auto encodedLength = static_cast<std::uint32_t>(
                payload.size() * 2U) | 1U;
            std::memcpy(
                finalBlock.data() + 60U,
                &encodedLength,
                sizeof(encodedLength));
            checksumTransform(state, finalBlock);
            std::array<std::byte, 16> result{};
            std::memcpy(result.data(), state.data(), result.size());
            return result;
        }

        [[nodiscard]] bool buildContainer(
            const DxbcContainer& container,
            std::vector<std::byte>& output)
        {
            const auto headerSize = kDxbcChunkOffsetsOffset +
                container.chunks.size() * sizeof(std::uint32_t);
            output.assign(headerSize, std::byte{});
            std::memcpy(output.data(), "DXBC", 4);
            writeU32(output, kDxbcPayloadOffset, container.version);
            writeU32(
                output,
                kDxbcChunkCountOffset,
                static_cast<std::uint32_t>(container.chunks.size()));
            std::vector<std::uint32_t> offsets;
            offsets.reserve(container.chunks.size());
            for (const auto& chunk : container.chunks) {
                while (output.size() % 4U != 0) {
                    output.push_back(std::byte{});
                }
                offsets.push_back(static_cast<std::uint32_t>(output.size()));
                output.insert(output.end(), chunk.tag.begin(), chunk.tag.end());
                const auto payloadSize = static_cast<std::uint32_t>(
                    chunk.payload.size());
                const auto sizeOffset = output.size();
                output.resize(output.size() + sizeof(payloadSize));
                std::memcpy(
                    output.data() + sizeOffset,
                    &payloadSize,
                    sizeof(payloadSize));
                output.insert(
                    output.end(),
                    chunk.payload.begin(),
                    chunk.payload.end());
            }
            for (std::size_t index = 0; index < offsets.size(); ++index) {
                writeU32(
                    output,
                    kDxbcChunkOffsetsOffset + index * sizeof(std::uint32_t),
                    offsets[index]);
            }
            writeU32(
                output,
                kDxbcSizeOffset,
                static_cast<std::uint32_t>(output.size()));
            const auto checksum = computeChecksum(
                std::span<const std::byte>{ output }.subspan(
                    kDxbcPayloadOffset));
            std::memcpy(
                output.data() + kDxbcChecksumOffset,
                checksum.data(),
                checksum.size());
            return true;
        }

        [[nodiscard]] bool isInstructionStart(
            const std::vector<InstructionRange>& ranges,
            const std::size_t position) noexcept
        {
            return std::ranges::any_of(
                ranges,
                [position](const InstructionRange range) noexcept {
                    return range.start == position;
                });
        }

        [[nodiscard]] bool patchOriginal(
            DxbcContainer& original,
            const PatchTemplate& sample,
            const PatchTemplate& blend,
            const WaterPatchContract& contract)
        {
            std::vector<std::uint32_t> words;
            std::vector<InstructionRange> ranges;
            if (!shaderWords(original, words) ||
                words.size() != contract.originalWordCount ||
                !instructionRanges(words, ranges) ||
                ranges.empty() ||
                (words[ranges.back().start] & 0x7FFU) != kOpcodeRet ||
                !isInstructionStart(
                    ranges, contract.sampleInsertionWord) ||
                !isInstructionStart(
                    ranges, contract.blendInsertionWord) ||
                (words[contract.sampleInsertionWord] & 0x7FFU) !=
                    contract.sampleInsertionOpcode ||
                (words[contract.blendInsertionWord] & 0x7FFU) !=
                    contract.blendInsertionOpcode) {
                return false;
            }

            std::optional<std::size_t> temporaryDeclaration;
            std::optional<std::size_t> firstExecutableWord;
            bool originalSceneColorDeclaration{};
            bool originalSceneDepthDeclaration{};
            bool originalSceneSamplerDeclaration{};
            bool originalWaterSettingsDeclaration{};
            bool originalWorldRadianceDeclaration{};
            bool originalWorldSamplerDeclaration{};
            for (const auto range : ranges) {
                const auto opcode = words[range.start] & 0x7FFU;
                if (opcode == kOpcodeDclTemps) {
                    if (temporaryDeclaration ||
                        range.end - range.start != 2U) {
                        return false;
                    }
                    temporaryDeclaration = range.start;
                }
                if (opcode < 0x58U || opcode > 0x78U) {
                    if (!firstExecutableWord) {
                        firstExecutableWord = range.start;
                    }
                    continue;
                }
                std::vector<Operand> operands;
                const std::span instruction{
                    words.data() + range.start,
                    range.end - range.start,
                };
                if (!instructionOperands(instruction, operands)) {
                    return false;
                }
                if (opcode == kOpcodeDclSampler &&
                    operands.size() == 1U &&
                    operands[0].type == kOperandSampler &&
                    registerIndex(operands[0])) {
                    const auto index = registerIndex(operands[0]);
                    originalSceneSamplerDeclaration |= index == 1U;
                    originalWorldSamplerDeclaration |= index == 3U;
                } else if (opcode == kOpcodeDclResource &&
                    !operands.empty() &&
                    operands[0].type == kOperandResource) {
                    const auto index = registerIndex(operands[0]);
                    originalSceneColorDeclaration |= index == 1U;
                    originalSceneDepthDeclaration |= index == 7U;
                    originalWorldRadianceDeclaration |= index == 3U;
                } else if (opcode == kOpcodeDclConstantBuffer &&
                    operands.size() == 1U) {
                    const auto binding = constantBufferRegister(operands[0]);
                    originalWaterSettingsDeclaration |= binding &&
                        binding->first == 13U;
                }
            }
            if (!temporaryDeclaration || !firstExecutableWord ||
                words[*temporaryDeclaration + 1U] !=
                    contract.originalTemporaryCount) {
                return false;
            }

            std::vector<std::uint32_t> additionalDeclarations;
            if (originalWaterSettingsDeclaration ||
                originalWorldRadianceDeclaration ||
                originalWorldSamplerDeclaration ||
                sample.waterSettingsDeclarationWords.empty() ||
                sample.worldRadianceDeclarationWords.empty() ||
                sample.worldSamplerDeclarationWords.empty()) {
                return false;
            }
            additionalDeclarations.insert(
                additionalDeclarations.end(),
                sample.waterSettingsDeclarationWords.begin(),
                sample.waterSettingsDeclarationWords.end());
            additionalDeclarations.insert(
                additionalDeclarations.end(),
                sample.worldSamplerDeclarationWords.begin(),
                sample.worldSamplerDeclarationWords.end());
            additionalDeclarations.insert(
                additionalDeclarations.end(),
                sample.worldRadianceDeclarationWords.begin(),
                sample.worldRadianceDeclarationWords.end());
            if (contract.injectSceneDeclarations) {
                if (originalSceneColorDeclaration ||
                    originalSceneDepthDeclaration ||
                    originalSceneSamplerDeclaration ||
                    sample.sceneColorDeclarationWords.empty() ||
                    sample.sceneDepthDeclarationWords.empty() ||
                    sample.sceneSamplerDeclarationWords.empty()) {
                    return false;
                }
                additionalDeclarations.insert(
                    additionalDeclarations.end(),
                    sample.sceneSamplerDeclarationWords.begin(),
                    sample.sceneSamplerDeclarationWords.end());
                additionalDeclarations.insert(
                    additionalDeclarations.end(),
                    sample.sceneColorDeclarationWords.begin(),
                    sample.sceneColorDeclarationWords.end());
                additionalDeclarations.insert(
                    additionalDeclarations.end(),
                    sample.sceneDepthDeclarationWords.begin(),
                    sample.sceneDepthDeclarationWords.end());
            }

            std::vector<std::uint32_t> sampleBody;
            std::vector<std::uint32_t> blendBody;
            std::vector<std::uint32_t> remapped;
            for (const auto& instruction : sample.body) {
                if (!remapTemplateInstruction(
                        instruction,
                        contract.sampleInputs,
                        contract.correctedReflectionTemporary,
                        contract.scratchTemporary,
                        sample.temporaryCount,
                        remapped)) {
                    return false;
                }
                sampleBody.insert(
                    sampleBody.end(), remapped.begin(), remapped.end());
            }
            for (const auto& instruction : blend.body) {
                if (!remapTemplateInstruction(
                        instruction,
                        contract.blendInputs,
                        contract.blendInputs[0].index,
                        contract.scratchTemporary,
                        blend.temporaryCount,
                        remapped)) {
                    return false;
                }
                blendBody.insert(
                    blendBody.end(), remapped.begin(), remapped.end());
            }

            const auto replacementTemporaryCount =
                contract.scratchTemporary +
                (std::max)({
                    sample.temporaryCount,
                    blend.temporaryCount,
                });
            words[*temporaryDeclaration + 1U] =
                replacementTemporaryCount;
            std::vector<std::uint32_t> patched;
            patched.reserve(
                words.size() + sampleBody.size() + blendBody.size() +
                additionalDeclarations.size());
            for (std::size_t index = 0; index < words.size(); ++index) {
                if (index == *firstExecutableWord) {
                    patched.insert(
                        patched.end(),
                        additionalDeclarations.begin(),
                        additionalDeclarations.end());
                }
                if (index == contract.sampleInsertionWord) {
                    patched.insert(
                        patched.end(), sampleBody.begin(), sampleBody.end());
                }
                if (index == contract.blendInsertionWord) {
                    patched.insert(
                        patched.end(), blendBody.begin(), blendBody.end());
                }
                patched.push_back(words[index]);
            }
            patched[1] = static_cast<std::uint32_t>(patched.size());
            auto& payload = original.chunks[original.shaderChunk].payload;
            payload.resize(patched.size() * sizeof(std::uint32_t));
            std::memcpy(payload.data(), patched.data(), payload.size());
            return true;
        }

        [[nodiscard]] bool transformForContract(
            const std::span<const std::byte> original,
            const std::span<const std::byte> sampleTemplate,
            const std::span<const std::byte> blendTemplate,
            std::vector<std::byte>& transformed,
            WaterShaderTransformFailure& failure,
            const WaterPatchContract& contract,
            const bool requireResourceDeclarations) noexcept
        {
            transformed.clear();
            failure = WaterShaderTransformFailure::kNone;
            try {
                if (original.size() != contract.originalSize ||
                    readU64(original, 4U) != contract.checksumLow ||
                    readU64(original, 12U) != contract.checksumHigh) {
                    failure = WaterShaderTransformFailure::
                        kInvalidOriginalIdentity;
                    return false;
                }
                DxbcContainer container;
                if (!parseContainer(original, container)) {
                    failure = WaterShaderTransformFailure::kInvalidContainer;
                    return false;
                }
                PatchTemplate sample;
                PatchTemplate blend;
                if (!extractTemplate(
                        sampleTemplate,
                        requireResourceDeclarations,
                        sample) ||
                    !extractTemplate(blendTemplate, false, blend)) {
                    failure = WaterShaderTransformFailure::kInvalidTemplate;
                    return false;
                }
                if (!patchOriginal(
                        container,
                        sample,
                        blend,
                        contract)) {
                    failure = WaterShaderTransformFailure::
                        kOriginalContractChanged;
                    return false;
                }
                if (!buildContainer(container, transformed)) {
                    failure = WaterShaderTransformFailure::kBuildFailed;
                    return false;
                }
                return true;
            } catch (const std::bad_alloc&) {
                transformed.clear();
                failure = WaterShaderTransformFailure::kOutOfMemory;
                return false;
            } catch (...) {
                transformed.clear();
                failure = WaterShaderTransformFailure::kBuildFailed;
                return false;
            }
        }
    }

    bool transformWaterReflectionShader(
        const std::span<const std::byte> original,
        const std::span<const std::byte> sampleTemplate,
        const std::span<const std::byte> blendTemplate,
        std::vector<std::byte>& transformed,
        WaterShaderTransformFailure& failure) noexcept
    {
        return transformForContract(
            original,
            sampleTemplate,
            blendTemplate,
            transformed,
            failure,
            closeWaterContract,
            true);
    }

    bool transformFarWaterReflectionShader(
        const std::span<const std::byte> original,
        const std::span<const std::byte> sampleTemplate,
        const std::span<const std::byte> blendTemplate,
        std::vector<std::byte>& transformed,
        WaterShaderTransformFailure& failure) noexcept
    {
        return transformForContract(
            original,
            sampleTemplate,
            blendTemplate,
            transformed,
            failure,
            farWaterContract,
            true);
    }
}
