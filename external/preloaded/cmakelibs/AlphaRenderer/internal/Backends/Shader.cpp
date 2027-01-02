#include "Shader.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace Alpha::Engine::Render {
namespace {

struct PacketReader {
    std::string_view data;

    std::uint32_t word() {
        if (data.size() < 4) return 0;
        std::uint32_t result;
        std::memcpy(&result, data.data(), sizeof(result));
        data.remove_prefix(sizeof(result));
        if constexpr (std::endian::native == std::endian::big) return std::byteswap(result);
        return result;
    }

    std::string_view label() {
        const auto length = word();
        if (!length || length > 255 || length > data.size()) return {};
        const auto name = data.substr(0, length);
        data.remove_prefix(length);
        if (name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != name.npos)
            return {};
        return name;
    }

    Status profiles(std::array<std::string, 4>& programs, bool fragment) {
        constexpr std::string_view versions[]{"#version 120", "#version 130", "#version 150", "#version 330"};
        for (std::size_t i = 0; i < programs.size(); ++i) {
            const auto size = word();
            if (size > data.size()) return fail("Truncated GLSL profile");
            const auto source = data.substr(0, size);
            if (!source.starts_with(versions[i]) || source.contains('\0')) return fail("Invalid GLSL profile");
            programs[i] = source;
            if (fragment && i != 0) {
                const auto tint = source.find("\nin vec4 alphaTint;");
                if (tint != source.npos) programs[i].insert(tint + 1, "flat ");
            }
            data.remove_prefix(size);
        }
        return {};
    }

    Status binary(std::vector<std::uint32_t>& code, std::size_t size, std::uint32_t model,
                  const std::array<std::uint32_t, 3>* local = nullptr) {
        if (size % 4 || size > data.size() || size < 24) return fail("Invalid SPIR-V size");
        code.resize(size / 4);
        for (auto& entry : code) entry = word();
        if (code[0] != 0x07230203 || code[1] != 0x10000) return fail("Expected SPIR-V 1.0");
        bool entry = false, group = false;
        for (std::size_t i = 5; i < code.size();) {
            const auto words = code[i] >> 16, op = code[i] & 0xffff;
            if (!words || words > code.size() - i) return fail("Truncated SPIR-V");
            if (op == 15) {
                if (entry || words < 5 || code[i+1] != model || code[i+3] != 0x6e69616d || (code[i+4] & 0xff))
                    return fail("Unexpected SPIR-V entry point");
                entry = true;
            } else if (local && op == 16 && words == 6 && code[i+2] == 17) {
                if (group || !std::equal(local->begin(), local->end(), code.begin() + i + 3))
                    return fail("Compute local size mismatch");
                group = true;
            }
            i += words;
        }
        if (!entry || (local && !group)) return fail("Missing SPIR-V stage metadata");
        return {};
    }

    Status stages(ShaderProgram& shader) {
        std::unordered_set<std::string_view> names;
        const auto role = word();
        if (role == 2) {
            if (!shader.fields.empty() || data.size() < 20) return fail("Invalid compute layout");
            for (auto& n : shader.localSize) {
                n = word();
                if (!n) return fail("Empty compute workgroup");
            }
            if (shader.localSize[2] != 1) return fail("Expected 2D compute workgroup");
            for (auto [list, buffers] : {std::pair{&shader.computeInputs, &shader.inputBuffers},
                                          {&shader.computeOutputs, &shader.outputBuffers}}) {
                const auto length = word();
                if (length > data.size() / 9) return fail("Truncated compute bindings");
                for (std::uint32_t i = 0; i < length; ++i) {
                    const auto buffer = word();
                    auto name = label();
                    if (buffer > 1 || name.empty() || !names.insert(name).second) return fail("Invalid compute binding");
                    list->emplace_back(name);
                    buffers->push_back(buffer != 0);
                }
            }
            if (shader.computeOutputs.empty()) return fail("Missing compute output");
            return {};
        }
        if (role != 1) return fail("Unknown shader role");
        const auto count = word();
        if (count > data.size() / 9) return fail("Truncated vertex attributes");
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto width = word();
            const auto name = label();
            if (width < 1 || width > 4 || name.empty() || !names.insert(name).second)
                return fail("Invalid vertex attribute");
            shader.attributes.push_back({std::string(name), 3+i, width});
        }
        for (auto [stage, model] : {std::pair{&shader.vertex, 0u}, {&shader.geometry, 3u},
                                    {&shader.hull, 1u}, {&shader.domain, 2u}}) {
            if (data.size() < 4) return fail("Truncated graphics stages");
            if (auto size = word()) {
                if (auto status = binary(stage->spirv, size, model); !status) return status;
            }
        }
        if (shader.hull.spirv.empty() != shader.domain.spirv.empty()) return fail("Incomplete tessellation stages");
        if (shader.vertex.spirv.empty() && count) return fail("Vertex attributes require a vertex program");
        if (!shader.vertex.spirv.empty()) return profiles(shader.vertex.profiles, false);
        return {};
    }
};

Result<ProgramPtr> decode(std::string_view data, std::uint64_t version, const std::string& path) {
    PacketReader packet{data};
    if (data.size() < 24 || data.size() > 16 * 1024 * 1024 || packet.word() != 0x41485341)
        return fail("Invalid shader packet");
    const auto format = packet.word();
    if (format < 1 || format > 5) return fail("Unsupported shader packet version");
    const auto checksum = packet.word();
    std::uint32_t hash = 2166136261u;
    for (unsigned char c : packet.data) hash = (hash ^ c) * 16777619u;
    if (hash != checksum) return fail("Shader checksum mismatch");
    const auto count = packet.word(), sourceSize = packet.word(), binarySize = packet.word();
    if (!sourceSize || (format < 3 && sourceSize > 1024 * 1024) || binarySize % 4 ||
        (format >= 3 && !binarySize) || sourceSize > packet.data.size() || binarySize > packet.data.size()-sourceSize ||
        count > (packet.data.size()-sourceSize-binarySize) / (format >= 4 ? 25 : 13) ||
        (format < 3 && count > sourceSize / 13))
        return fail("Invalid shader dimensions");
    auto shader = std::make_shared<ShaderProgram>();
    shader->version = version;
    shader->extended = format >= 2;
    shader->path = path;
    shader->fields.reserve(count);
    std::unordered_set<std::string_view> names;
    std::size_t cursor = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto raw = packet.word(), index = packet.word(), length = packet.word();
        const auto elements = format >= 4 ? packet.word() : 1u;
        const auto stride = format >= 4 ? packet.word() : 0u;
        const auto rows = format >= 4 ? packet.word() : 1u;
        if (raw > 6 || !length || length > 255 || length > packet.data.size()) return fail("Invalid shader field");
        const auto name = packet.data.substr(0, length);
        packet.data.remove_prefix(length);
        if (name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != name.npos ||
            !names.insert(name).second)
            return fail("Invalid or duplicate shader field");
        const auto kind = static_cast<ShaderKind>(raw);
        if (!elements || !rows || rows > 4 || (rows > 1 && raw != rows + 1) ||
            (stride ? (stride != 4 * rows || kind == ShaderKind::Sampler) : elements != 1))
            return fail("Invalid shader field shape");
        if (kind == ShaderKind::Sampler) {
            if (index != shader->samplerCount++ || (!shader->extended && index >= 3))
                return fail("Invalid sampler slot");
        } else {
            constexpr std::size_t sizes[]{1, 1, 1, 2, 3, 4};
            const auto alignment = stride || rows > 1 ? 4u : std::bit_ceil(sizes[raw]);
            const auto expected = (cursor + alignment - 1) & ~(alignment - 1);
            const bool boundary = format >= 3 && index == ((cursor + 3) & ~std::size_t{3});
            const auto words = stride ? std::uint64_t(stride) * elements : rows > 1 ? 4 * rows : sizes[raw];
            if ((index != expected && !boundary) || index + words > UINT32_MAX / 4 ||
                (!shader->extended && index + words > ShaderProgram::maxPushWords))
                return fail("Invalid shader constant offset");
            cursor = index + words;
        }
        shader->fields.push_back({std::string(name), kind, index, elements, stride, rows});
    }
    if (packet.data.size() != std::size_t(sourceSize) + binarySize)
        return fail("Invalid shader payload length");
    shader->wordCount = shader->extended ? (cursor + 3) / 4 * 4 : cursor;
    PacketReader source{packet.data.substr(0, sourceSize)};
    packet.data.remove_prefix(sourceSize);
    if (format == 5) {
        const auto split = source.word();
        if (split % 4 || split >= shader->wordCount || shader->wordCount - split > ShaderProgram::maxPushWords ||
            std::ranges::none_of(shader->fields, [split](const ShaderField& field) {
                return field.kind != ShaderKind::Sampler && field.index == split;
            }))
            return fail("Invalid fragment push constant range");
        shader->uniformWords = split;
    } else if (shader->extended) {
        shader->uniformWords = shader->wordCount;
    }
    if (format >= 4) {
        if (auto status = source.stages(*shader); !status) return std::unexpected(status.error());
    }
    const bool compute = !shader->computeOutputs.empty();
    if (format >= 3) {
        if (!compute) {
            if (auto status = source.profiles(shader->profiles, true); !status) return std::unexpected(status.error());
        }
        if (!source.data.empty()) return fail("Unexpected GLSL profile data");
    } else {
        shader->glsl = source.data;
        if (shader->glsl.contains('\0')) return fail("Invalid GLSL text");
    }
    if (binarySize) {
        if (auto status = packet.binary(shader->spirv, binarySize, compute ? 5 : 4,
                                        compute ? &shader->localSize : nullptr); !status)
            return std::unexpected(status.error());
    }
    return shader;
}

}

bool ShaderProgram::supportsCompute(const ShaderLimits& limits) const noexcept {
    const auto [x, y, z] = localSize;
    if (!limits.compute || computeOutputs.empty() || !x || !y || z != 1 ||
        x > limits.computeGroup[0] || y > limits.computeGroup[1] ||
        x > limits.computeInvocations / y || computeInputs.size() + computeOutputs.size() > limits.computeResources)
        return false;
    const auto sampled = std::size_t(std::ranges::count(inputBuffers, false));
    const auto images = std::size_t(std::ranges::count(outputBuffers, false));
    const auto buffers = inputBuffers.size() - sampled + outputBuffers.size() - images;
    return images <= limits.storageImages && buffers <= limits.storageBuffers &&
           (!sampled || sampled - 1 <= limits.samplers);
}

Result<ProgramPtr> loadShader(const ResourceAccess& host, const std::string& name,
                              const ProgramPtr& current, bool vulkan, ShaderLimits limits, bool compute) {
    auto path = name;
    if (path.ends_with(".shade") || path.ends_with(".slang")) path.resize(path.size() - 6);
    else if (path.ends_with(".avariant")) path.resize(path.size() - 9);
    if (!path.ends_with(".ashader")) path += ".ashader";
    struct Request {
        const std::string& path;
        const ProgramPtr& current;
        Result<ProgramPtr> result{};
    } request{path, current};
    const auto receive = [](void* context, const char* bytes, std::size_t size, std::uint64_t version) noexcept {
        auto& r = *static_cast<Request*>(context);
        if (!bytes || !size || !version) return;
        if (r.current && r.current->version == version && r.current->path == r.path) r.result = r.current;
        else r.result = decode({bytes, size}, version, r.path);
    };
    if (name.empty() || name.contains('\0') || !host.readResource ||
        !host.readResource(host.context, path.c_str(), receive, &request))
        return fail("Cannot read shader " + path);
    if (!request.result) return fail(path + ": " + request.result.error());
    if (!*request.result) return fail("Empty shader " + path);
    const auto& shader = **request.result;
    if (compute != !shader.computeOutputs.empty()) return fail(path + ": shader role does not match pass");
    if (compute && (!vulkan || !shader.supportsCompute(limits)))
        return fail(path + ": compute stage or bindings not supported on this device");
    if (!shader.geometry.spirv.empty() && (!vulkan || !limits.geometry))
        return fail(path + ": geometry shaders not supported on this device");
    if (!shader.hull.spirv.empty() && (!vulkan || !limits.tessellation))
        return fail(path + ": tessellation not supported on this device");
    if (vulkan && shader.spirv.empty()) return fail("Build " + path + " with glslc for Vulkan");
    const auto words = vulkan ? shader.uniformWords : shader.wordCount;
    if (words > limits.words)
        return fail(path + " needs " + std::to_string(words * 4) +
                    " bytes of shader parameters, device supports " + std::to_string(limits.words * 4));
    if (shader.samplerCount > limits.samplers)
        return fail(path + " needs " + std::to_string(shader.samplerCount + 1) +
                    " textures including albedo, device supports " + std::to_string(limits.samplers + 1));
    return std::move(request.result);
}

Status ShaderPacket::prepare(ProgramPtr next, std::size_t count) {
    if (count > draws.max_size() ||
        (count && (next->wordCount > words.max_size() / count || next->samplerCount > textures.max_size() / count)))
        return fail("Shader data exceeds addressable memory");
    program = std::move(next);
    draws.clear();
    shadows.reset();
    streams.clear();
    draws.reserve(count);
    images.clear();
    words.assign(count * program->wordCount, 0);
    textures.resize(count * program->samplerCount);
    return {};
}

namespace {
constexpr unsigned widths[]{1, 1, 1, 2, 3, 4};
constexpr FieldKind fieldTypes[]{FieldKind::Float, FieldKind::Int, FieldKind::Bool,
    FieldKind::Vec2, FieldKind::Vec3, FieldKind::Vec4, FieldKind::Texture};

bool block(const ShaderField& f) { return f.stride || f.rows > 1 || f.count > 1; }

unsigned smallArray(FieldKind kind) {
    return kind == FieldKind::Vec2 ? 2 : kind == FieldKind::Vec3 ? 3 : kind == FieldKind::Vec4 ? 4 : 0;
}

Status captureBlock(const ShaderField& f, std::span<std::uint32_t> words, const MaterialParameter* dynamic,
                    const ComponentField* field, const void* object) {
    const auto width = widths[std::to_underlying(f.kind)];
    const auto rows = f.count * f.rows;
    if (!rows || f.index > words.size() || rows > (words.size() - f.index) / 4)
        return fail("Invalid uniform range for " + f.name);
    auto* dest = words.data() + f.index;
    const auto scalar = f.kind == ShaderKind::Bool ? FieldKind::Bool :
                        f.kind == ShaderKind::Int ? FieldKind::Int : FieldKind::Float;
    if (dynamic) {
        if (std::to_underlying(dynamic->kind) != std::to_underlying(f.kind) ||
            scalar != FieldKind::Float || dynamic->rows.size() != rows * width)
            return fail("Wrong row shape for " + f.name);
        for (std::size_t row = 0; row < rows; ++row) {
            for (unsigned i = 0; i < width; ++i) {
                const float value = dynamic->rows[row * width + i];
                if (!std::isfinite(value)) return fail("Non-finite material row " + f.name);
                dest[row * 4 + i] = std::bit_cast<std::uint32_t>(value);
            }
        }
        return {};
    }
    if (!field) return fail("Missing shader field " + f.name);
    FieldValue value{};
    FieldBlock output{dest, rows, width, scalar};
    if (field->kind == FieldKind::Block) value.block = &output;
    if (!field->read(object, value)) return fail("Invalid array or matrix for " + f.name);
    if (field->kind != FieldKind::Block) {
        if (scalar != FieldKind::Float || width != 1 || smallArray(field->kind) != rows)
            return fail("Invalid scalar array for " + f.name);
        for (std::size_t i = 0; i < rows; ++i) dest[i * 4] = std::bit_cast<std::uint32_t>(value.numbers[i]);
    }
    return {};
}
}

Status ShaderPlan::build(const ShaderProgram& shader, std::span<const ComponentView> views) {
    std::unordered_map<std::string_view, Input> fields;
    fields.reserve(shader.fields.size());
    for (std::size_t i = 0; i < views.size(); ++i) {
        for (const auto& field : std::span(views[i].fields, views[i].count)) {
            auto [it, inserted] = fields.try_emplace(field.name, Input{i, &field});
            if (!inserted) it->second.field = nullptr;
        }
    }
    std::vector<Input> inputs;
    inputs.reserve(shader.fields.size());
    for (const auto& uniform : shader.fields) {
        auto it = fields.find(uniform.name);
        if (it == fields.end()) {
            inputs.push_back({});
            continue;
        }
        const auto matched = it->second;
        if (!matched.field) return fail("Ambiguous shader field " + uniform.name);
        if (!block(uniform) && matched.field->kind != fieldTypes[std::to_underlying(uniform.kind)])
            return fail("Wrong type for shader field " + uniform.name);
        inputs.push_back(matched);
    }
    inputs_ = std::move(inputs);
    schemas_.clear();
    for (const auto& view : views) schemas_.push_back(view.schema);
    version_ = shader.version;
    return {};
}

Status ShaderPlan::capture(const ResourceAccess& host, ComponentReader reader, std::span<const std::string> names,
                           ShaderPacket& packet, std::vector<ComponentView>& views, const ShaderPacket* fallback,
                           std::span<const MaterialParameter> parameters) {
    const auto& program = *packet.program;
    views.clear();
    bool rebuild = version_ != program.version || schemas_.size() != names.size();
    for (const auto& name : names) {
        if (!reader.find || name.empty() || name.contains('\0')) return fail("Invalid shader component");
        const auto view = reader.find(reader.context, name.c_str());
        if (!view.instance || !view.schema) return fail("Missing or ambiguous shader component " + name);
        rebuild = rebuild || schemas_[views.size()] != view.schema;
        views.push_back(view);
    }
    if (rebuild) {
        if (auto status = build(program, views); !status) return status;
    }
    const auto index = packet.draws.size();
    auto& draw = packet.draws.emplace_back(ShaderDraw{&program,
        std::span(packet.words).subspan(index * program.wordCount, program.wordCount),
        std::span(packet.textures).subspan(index * program.samplerCount, program.samplerCount)});
    std::size_t used = 0;
    for (std::size_t i = 0; i < inputs_.size(); ++i) {
        const auto& uniform = program.fields[i];
        const auto [slot, field] = inputs_[i];
        FieldValue value{};
        const auto dynamic = std::ranges::find(parameters, uniform.name, &MaterialParameter::name);
        if (dynamic != parameters.end()) ++used;
        if (block(uniform)) {
            auto result = captureBlock(uniform, draw.words, dynamic == parameters.end() ? nullptr : &*dynamic,
                                       field, field ? views[slot].instance : nullptr);
            if (!result) return result;
            continue;
        }
        if (dynamic != parameters.end()) {
            if (!dynamic->rows.empty()) return fail("Unexpected material rows for " + uniform.name);
            using Kind = MaterialParameter::Kind;
            constexpr Kind kinds[]{Kind::Float, Kind::Int, Kind::Bool, Kind::Vec2, Kind::Vec3, Kind::Vec4, Kind::Texture};
            if (dynamic->kind != kinds[std::to_underlying(uniform.kind)])
                return fail("Wrong type for material parameter " + uniform.name);
            for (std::size_t j = 0; j < dynamic->numbers.size(); ++j) {
                if (!std::isfinite(dynamic->numbers[j])) return fail("Non-finite parameter " + uniform.name);
                value.numbers[j] = dynamic->numbers[j];
            }
            value.integer = dynamic->integer;
            value.text = dynamic->path.data();
            value.length = dynamic->path.size();
        } else {
            if (!field) return fail("Missing shader field " + uniform.name);
            if (!field->read(views[slot].instance, value)) return fail("Out of range shader field " + uniform.name);
        }
        if (uniform.kind == ShaderKind::Sampler) {
            if (!value.text || !value.length) return fail("Empty texture path for " + uniform.name);
            const std::string_view path(value.text, value.length);
            auto it = packet.images.find(path);
            if (it == packet.images.end()) {
                Asset<Texture> texture;
                if (fallback) {
                    auto old = fallback->images.find(path);
                    if (old != fallback->images.end()) texture = old->second;
                }
                auto key = std::string(path);
                if (!texture) {
                    auto loaded = host.assets.load<Texture>(key);
                    if (!loaded) return fail(uniform.name + ": " + loaded.error());
                    texture = std::move(*loaded);
                }
                it = packet.images.emplace(std::move(key), std::move(texture)).first;
            }
            draw.textures[uniform.index] = &it->second;
        } else if (uniform.kind == ShaderKind::Int || uniform.kind == ShaderKind::Bool) {
            draw.words[uniform.index] = std::bit_cast<std::uint32_t>(value.integer);
        } else {
            const auto n = widths[std::to_underlying(uniform.kind)];
            for (unsigned j = 0; j < n; ++j)
                draw.words[uniform.index + j] = std::bit_cast<std::uint32_t>(value.numbers[j]);
        }
    }
    if (used != parameters.size()) {
        for (const auto& parameter : parameters)
            if (std::ranges::find(program.fields, parameter.name, &ShaderField::name) == program.fields.end())
                return fail("Unknown material parameter " + parameter.name);
        return fail("Duplicate material parameter");
    }
    return {};
}

}
