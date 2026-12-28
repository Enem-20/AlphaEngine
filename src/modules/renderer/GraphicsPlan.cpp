#include "GraphicsPlan.hpp"
#include <Alpha/Json/Json.hpp>
#include <cmath>

namespace Alpha::Engine::Render {
namespace {

Result<std::array<float, 4>> vector4(const Json::Value& value, bool color) {
    const auto* list = value.getIf<Json::Array>();
    if (!list || list->size() != 4) return fail("Expected four numbers");
    std::array<float, 4> out;
    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto& item = (*list)[i];
        double number;
        if (auto* x = item.getIf<double>()) number = *x;
        else if (auto* n = item.getIf<std::int64_t>()) number = static_cast<double>(*n);
        else if (auto* u = item.getIf<std::uint64_t>()) number = static_cast<double>(*u);
        else return fail("Expected a number");
        if (!std::isfinite(number) || std::abs(number) > std::numeric_limits<float>::max())
            return fail("Parameter out of float range");
        if (color && (number < 0 || number > 1)) return fail("Background channels must be in [0, 1]");
        out[i] = static_cast<float>(number);
    }
    return out;
}

bool relative(std::string_view name) {
    if (name.starts_with('/') || name.contains(':') || name.contains('\\')) return false;
    while (true) {
        const auto end = name.find('/');
        const auto part = name.substr(0, end);
        if (part.empty() || part == "." || part == "..") return false;
        if (end == name.npos) return true;
        name.remove_prefix(end + 1);
    }
}

const std::string* text(const Json::Value& value) {
    auto s = value.getIf<std::string>();
    return s && !s->empty() && !s->contains('\0') ? s : nullptr;
}

double number(const Json::Value& value) {
    if (auto x = value.getIf<double>()) return *x;
    if (auto x = value.getIf<std::int64_t>()) return static_cast<double>(*x);
    if (auto x = value.getIf<std::uint64_t>()) return static_cast<double>(*x);
    return std::numeric_limits<double>::quiet_NaN();
}

Status camera(const Json::Value& data, GraphCamera& output) {
    auto fields = data.getIf<Json::Object>();
    if (!fields) return fail("Expected a camera object");
    for (auto& [key, value] : *fields) {
        if (key == "verticalFov") {
            double fov = number(value);
            if (!(fov > 0 && fov < 180)) return fail("Invalid camera field of view");
            output.verticalFov = static_cast<float>(fov);
            continue;
        }
        auto v = value.getIf<Json::Array>();
        if ((key != "position" && key != "rotation") || !v || v->size() != 3)
            return fail("Expected camera position or rotation with three numbers");
        std::array<float, 3> xyz;
        for (int i = 0; i < 3; ++i) {
            double x = number((*v)[i]);
            if (!std::isfinite(x) || std::abs(x) > std::numeric_limits<float>::max())
                return fail("Invalid camera vector");
            xyz[i] = static_cast<float>(x);
        }
        (key == "position" ? output.position : output.rotation) = Vec3{xyz[0], xyz[1], xyz[2]};
    }
    return {};
}

Status drawField(ScenePass& pass, const std::string& key, const Json::Value& value) {
    if (key == "mask" || key == "cameraChannel") {
        auto n = number(value);
        if (!(n >= 0 && n <= UINT32_MAX && n == std::floor(n))) return fail("Expected an unsigned integer for " + key);
        if (key == "mask") pass.mask = static_cast<unsigned>(n);
        else {
            if (pass.camera) return fail("Specify either camera or cameraChannel");
            pass.channel = static_cast<unsigned>(n);
        }
        return {};
    }
    if (key == "camera") {
        if (pass.channel) return fail("Specify either camera or cameraChannel");
        return camera(value, pass.camera.emplace());
    }
    auto s = text(value);
    if (!s) return fail("Expected a string for " + key);
    if (key == "layer") pass.layer = *s;
    else if (key == "material") {
        if (!relative(*s)) return fail("Expected a relative material path");
        pass.material.source = *s;
    } else if (key == "space") {
        if (*s == "screen") pass.space = ScenePass::Space::Screen;
        else if (*s == "world") pass.space = ScenePass::Space::World;
        else return fail("Expected world or screen for space");
    } else return fail("Unknown draw field " + key);
    return {};
}

Result<GraphSource> graphPass(const Json::Value& entry, std::vector<ScenePass>& passes) {
    auto fields = entry.getIf<Json::Object>();
    if (!fields || bool(entry.find("target")) == bool(entry.find("targets")))
        return fail("Every graph pass requires either target or targets");
    GraphSource source;
    auto& node = source.node;
    std::string type;
    ScenePass base;
    bool draw = false;
    const Json::Array* draws = nullptr;
    for (auto& [key, value] : *fields) {
        if (key == "targets") {
            auto outputs = value.getIf<Json::Array>();
            if (!outputs || outputs->empty()) return fail("Expected a nonempty array of compute targets");
            for (const auto& output : *outputs) {
                if (!text(output) || *text(output) == "screen") return fail("Expected an intermediate target name");
                if (node.target.empty()) node.target = *text(output);
                else node.extra.push_back({*text(output)});
            }
        } else if (key == "fallback") {
            auto add = [&](const Json::Value& item) {
                auto path = text(item);
                if (!path || !relative(*path)) return false;
                source.fallback.push_back(*path);
                return true;
            };
            if (auto paths = value.getIf<Json::Array>()) {
                if (paths->empty()) return fail("Expected fallback shader paths");
                for (auto& path : *paths) if (!add(path)) return fail("Invalid fallback shader path");
            } else if (!add(value)) return fail("Expected a fallback shader or an array of shader paths");
        } else if (key == "inputs") {
            if (entry.find("input")) return fail("Specify either input or inputs");
            if (auto names = value.getIf<Json::Object>()) {
                for (auto& [binding, ref] : *names) {
                    if (binding.empty() || binding.contains('\0') || !text(ref)) return fail("Invalid named input");
                    source.named.emplace(binding, *text(ref));
                }
            } else if (auto refs = value.getIf<Json::Array>()) {
                for (auto& ref : *refs) {
                    if (!text(ref)) return fail("Expected an input target name");
                    source.inputs.push_back(*text(ref));
                }
            } else return fail("Expected inputs object or array");
        } else if (key == "scale") {
            node.extent.scale = number(value);
            if (!std::isfinite(node.extent.scale) || node.extent.scale <= 0 || entry.find("resolution"))
                return fail("Specify a positive scale or a fixed resolution");
        } else if (key == "resolution") {
            auto dimensions = value.getIf<Json::Array>();
            if (!dimensions || dimensions->size() != 2) return fail("Expected [width,height]");
            for (int i = 0; i < 2; ++i) {
                auto dim = number((*dimensions)[i]);
                if (!(dim >= 1 && dim <= INT32_MAX && dim == std::floor(dim))) return fail("Invalid graph resolution");
                node.extent.resolution[i] = static_cast<std::uint32_t>(dim);
            }
        } else if (key == "draws") {
            draws = value.getIf<Json::Array>();
            if (!draws) return fail("Expected a draws array");
        } else if (key == "textures") {
            const auto* names = value.getIf<Json::Array>();
            if (!names || names->empty() || entry.find("input") || entry.find("inputs"))
                return fail("Specify textures as an array of named render targets without input or inputs");
            for (const auto& name : *names) {
                const auto* target = text(name);
                if (!target || std::ranges::find(source.inputs, *target) != source.inputs.end())
                    return fail("Expected distinct render texture names");
                source.inputs.push_back(*target);
            }
            base.textures = source.inputs;
            node.selectiveTextures = true;
        } else if (key == "camera" || key == "cameraChannel" || key == "mask") {
            if (auto status = drawField(base, key, value); !status) return std::unexpected(status.error());
        } else if (key == "params") {
            auto params = vector4(value, false);
            if (!params) return std::unexpected(params.error());
            node.params = *params;
        } else if (key == "enabled") {
            auto b = value.getIf<bool>();
            if (!b) return fail("Expected a boolean for enabled");
            source.enabled = *b;
        } else {
            auto s = text(value);
            if (!s) return fail("Expected a string for " + key);
            if (key == "name") node.name = *s;
            else if (key == "target") node.target = *s;
            else if (key == "input") source.inputs.push_back(*s);
            else if (key == "type") type = *s;
            else if (key == "shader") {
                if (!relative(*s)) return fail("Expected a relative shader path");
                source.shader = *s;
            } else {
                draw = true;
                if (auto status = drawField(base, key, value); !status) return std::unexpected(status.error());
            }
        }
    }
    if (node.name.empty()) node.name = node.target;
    const bool hasInputs = !source.named.empty() || !source.inputs.empty();
    const bool geometry = draw || draws || base.camera || base.channel || entry.find("mask") || node.selectiveTextures;
    if (type.empty()) type = !geometry && hasInputs && (!source.shader.empty() || node.target == "screen")
        ? "fullscreen" : "scene";
    if (type == "compute") {
        if (geometry || source.shader.empty() || node.target == "screen")
            return fail("Compute passes require a kernel and intermediate targets without drawing filters");
        if (!hasInputs && (!source.enabled || !source.fallback.empty()))
            return fail("A compute pass needs an input for bypass or fullscreen fallback");
        if (!source.fallback.empty() && source.fallback.size() != 1 + node.extra.size())
            return fail("Provide one fallback fragment shader per compute target");
        node.kind = GraphKind::Compute;
        return source;
    }
    if (entry.find("targets") || entry.find("fallback")) return fail("targets and fallback require a compute pass");
    if (node.target == "screen" && node.extent != GraphExtent{}) return fail("screen uses the window extent");
    if (type == "fullscreen") {
        if (geometry) return fail("Fullscreen passes cannot filter geometry");
        node.kind = GraphKind::Fullscreen;
        if (source.shader.empty() && entry.find("params")) return fail("A copy has no shader parameters");
        return source;
    }
    if (node.target == "screen") return fail("Render geometry into a named target before screen");
    if (entry.find("params") || !source.enabled) return fail("Bypass and params require fullscreen or compute");
    if (type != "scene" && type != "depth") return fail("Expected scene, depth, fullscreen or compute");
    if (draws && draw) return fail("Move the drawing filters inside draws");
    if (type == "depth") {
        if (source.shader.empty()) return fail("Depth passes require a depth encoding shader");
        node.kind = GraphKind::Depth;
    }
    node.firstPass = static_cast<std::uint32_t>(passes.size());
    auto add = [&](ScenePass pass) -> Status {
        if (!source.shader.empty()) {
            if (!pass.material.source.empty()) return fail("Specify either a shader override or a material");
            pass.material.shader = source.shader;
        }
        if (type == "depth") {
            if (pass.space == ScenePass::Space::Screen) return fail("Depth requires world geometry");
            pass.space = ScenePass::Space::World;
            pass.depth = true;
            pass.material.blend = "opaque";
        }
        passes.push_back(std::move(pass));
        ++node.passCount;
        return {};
    };
    if (draws) {
        for (auto& item : *draws) {
            auto spec = item.getIf<Json::Object>();
            if (!spec) return fail("Expected a draw object");
            auto pass = base;
            for (auto& [key, value] : *spec)
                if (auto status = drawField(pass, key, value); !status) return std::unexpected(status.error());
            if (auto status = add(std::move(pass)); !status) return std::unexpected(status.error());
        }
    } else if (auto status = add(std::move(base)); !status) return std::unexpected(status.error());
    return source;
}

Status selectPass(std::vector<GraphSource>& graph, GraphSource& source, const ResourceAccess& host,
                  bool vulkan, ShaderLimits limits) {
    const auto& node = source.node;
    if (node.kind != GraphKind::Compute) {
        graph.push_back(source);
        return {};
    }
    if (source.enabled && vulkan && limits.compute) {
        ShaderLimits probe{.compute = true, .storageImages = UINT32_MAX, .storageBuffers = UINT32_MAX};
        auto kernel = loadShader(host, source.shader, node.program, true, probe, true);
        if (!kernel) return fail(node.name + ": " + kernel.error());
        source.node.program = std::move(*kernel);
        if (node.program->supportsCompute(limits)) {
            graph.push_back(source);
            return {};
        }
    }
    if (source.enabled && source.fallback.empty())
        return fail(node.name + ": insufficient compute support, supply a fullscreen fallback");
    auto filter = source;
    filter.fallback.clear();
    filter.node.kind = GraphKind::Fullscreen;
    filter.node.extra.clear();
    filter.node.program.reset();
    filter.node.effectName = node.name;
    if (filter.named.size() == 1) {
        filter.inputs.push_back(filter.named.begin()->second);
        filter.named.clear();
    }
    for (std::size_t i = 0; i <= node.extra.size(); ++i) {
        auto& pass = graph.emplace_back(filter);
        if (i) {
            pass.node.target = node.extra[i - 1].target;
            pass.node.name += "." + pass.node.target;
        }
        if (source.enabled) pass.shader = source.fallback[i];
    }
    return {};
}

bool fragmentOnly(const ShaderProgram& program) {
    return program.vertex.spirv.empty() && program.geometry.spirv.empty() &&
           program.hull.spirv.empty() && program.domain.spirv.empty() && program.computeOutputs.empty();
}

}

Result<GraphicsPlan::Definition> GraphicsPlan::parse(std::string_view text) {
    auto doc = Json::Codec{}.parse(text);
    if (!doc) return std::unexpected(std::move(doc).error());
    const auto* root = doc->getIf<Json::Object>();
    if (!root) return fail("Expected a graphics object");
    Definition result;
    for (const auto& [key, value] : *root) {
        if (key == "background") {
            auto color = vector4(value, true);
            if (!color) return fail("background: " + color.error());
            result.background = *color;
            continue;
        }
        const bool post = key == "effects";
        if (!post && key != "passes") return fail("Unknown graphics field: " + key);
        const auto* list = value.getIf<Json::Array>();
        if (!list) return fail("Expected an array for " + key);
        if (!post) result.passes.clear();
        if (!post && std::ranges::any_of(*list, [](const auto& entry) {
                return entry.find("target") || entry.find("targets");
            })) {
            if (root->contains("effects")) return fail("Place all effects in the graph passes array");
            for (const auto& entry : *list) {
                auto source = graphPass(entry, result.passes);
                if (!source) return std::unexpected(source.error());
                result.graph.push_back(std::move(*source));
            }
            continue;
        }
        for (const auto& entry : *list) {
            const auto* fields = entry.getIf<Json::Object>();
            if (!fields) return fail("Expected an object in " + key);
            bool enabled = true;
            ScenePass pass;
            Effect effect;
            for (const auto& [field, item] : *fields) {
                if (field == "enabled") {
                    auto* flag = item.getIf<bool>();
                    if (!flag) return fail("Expected a boolean for enabled");
                    enabled = *flag;
                } else if (!post) {
                    if (auto status = drawField(pass, field, item); !status) return std::unexpected(status.error());
                } else if (field == "optional") {
                    auto* flag = item.getIf<bool>();
                    if (!flag) return fail("Expected a boolean for optional");
                    effect.optional = *flag;
                } else if (field == "params") {
                    auto params = vector4(item, false);
                    if (!params) return fail("params: " + params.error());
                    effect.params = *params;
                } else {
                    const auto* str = item.getIf<std::string>();
                    if (!str || str->empty() || str->contains('\0')) return fail("Expected a string for " + field);
                    if (field == "shader") {
                        if (!relative(*str)) return fail("Expected a relative shader path");
                        effect.shader = *str;
                    } else if (field == "name") effect.name = *str;
                    else return fail("Unknown field in " + key + ": " + field);
                }
            }
            if (post && effect.shader.empty()) return fail("Missing effect shader");
            if (!enabled) continue;
            if (post) result.effects.push_back(std::move(effect));
            else result.passes.push_back(std::move(pass));
        }
    }
    return result;
}

Status GraphicsPlan::load(const ResourceAccess& host, bool vulkan, ShaderLimits limits, const std::string& source) {
    if (source.contains('\0') || !relative(source)) return fail("Expected a relative graphics profile path");
    const auto receive = [](void* ptr, const char* bytes, std::size_t size, std::uint64_t version) noexcept {
        auto& plan = *static_cast<GraphicsPlan*>(ptr);
        if (version == plan.seen_) return;
        plan.seen_ = version;
        plan.requested_ = parse(bytes ? std::string_view(bytes, size) : std::string_view{});
    };
    if (!host.readResource || !host.readResource(host.context, source.c_str(), receive, this)) {
        if (source != "graphics.json") return fail("Cannot read graphics profile");
        if (seen_) *this = GraphicsPlan{};
        return {};
    }
    if (!requested_) return fail(requested_.error());
    std::vector<GraphSource> selected;
    if (std::ranges::any_of(requested_->graph, [](const auto& item) { return item.node.kind == GraphKind::Compute; })) {
        selected.reserve(requested_->graph.size());
        for (auto& pass : requested_->graph)
            if (auto status = selectPass(selected, pass, host, vulkan, limits); !status) return status;
    }
    auto& sources = selected.empty() ? requested_->graph : selected;
    bool changed = !style_ || active_ != seen_ || programs_.size() != sources.size();
    for (std::size_t i = 0; i < sources.size(); ++i) {
        auto& source = sources[i];
        if (!source.enabled || source.shader.empty()) continue;
        if (source.node.kind == GraphKind::Compute) {
            if (!changed && source.node.program != programs_[i]) changed = true;
            continue;
        }
        const auto& current = i < programs_.size() ? programs_[i] : source.node.program;
        auto shader = loadShader(host, source.shader, current, vulkan, limits);
        if (!shader) return fail(source.node.name + ": " + shader.error());
        if (source.node.kind == GraphKind::Fullscreen && !fragmentOnly(**shader))
            return fail(source.node.name + ": fullscreen passes require a fragment-only shader");
        if (source.node.kind != GraphKind::Fullscreen && !(*shader)->fields.empty())
            return fail(source.node.name + ": use a material for geometry shaders with component fields");
        if (!changed && *shader != programs_[i]) changed = true;
        source.node.program = std::move(*shader);
    }
    if (changed) {
        for (const auto& pass : requested_->passes) {
            if (pass.material.source.empty()) continue;
            auto material = host.assets.load<Material>(pass.material.source);
            if (!material) return fail(pass.material.source + ": " + material.error());
        }
    }
    std::size_t index = 0;
    for (auto& effect : requested_->effects) {
        auto shader = loadShader(host, effect.shader, effect.program, vulkan, limits);
        if (!shader) {
            if (!effect.optional) return std::unexpected(std::move(shader).error());
            if (host.log && effect.diagnostic != shader.error()) {
                effect.diagnostic = std::move(shader).error();
                host.log(host.context, ("Skipping optional effect: " + effect.diagnostic).c_str());
            }
            effect.program.reset();
            continue;
        }
        effect.diagnostic.clear();
        if (!fragmentOnly(**shader)) return fail(effect.shader + ": effects require a fragment-only shader");
        if (!(*shader)->fields.empty())
            return fail(effect.shader + ": use the second shade argument for post-process parameters");
        if (!changed && (index == style_->effects.size() || *shader != style_->effects[index].program))
            changed = true;
        effect.program = std::move(*shader);
        ++index;
    }
    if (!changed && index != style_->effects.size()) changed = true;
    if (changed) {
        auto next = std::make_shared<FrameStyle>();
        next->background = requested_->background;
        if (!sources.empty()) {
            auto graph = compileGraph(sources);
            if (!graph) return std::unexpected(graph.error());
            next->graph = std::make_shared<RenderGraph>(std::move(*graph));
            auto bypass = std::make_shared<FrameStyle>(*next);
            bypass->graph = filterGraph(*next->graph, GraphicsProfile{.postProcessing=false});
            unfiltered_ = std::move(bypass);
            for (auto& pass : requested_->passes) pass.active = false;
            for (auto& node : next->graph->nodes)
                for (std::uint32_t i = 0; i < node.passCount; ++i)
                    requested_->passes[node.firstPass+i].active = true;
        } else unfiltered_ = requested_->effects.empty() ? next : std::make_shared<FrameStyle>(*next);
        programs_.clear();
        for (const auto& source : sources) programs_.push_back(source.node.program);
        for (const auto& effect : requested_->effects) {
            if (!effect.program) continue;
            next->effects.push_back({effect.program, effect.params, effect.name.empty() ? effect.shader : effect.name});
        }
        customized_.reset();
        passes_ = requested_->passes;
        style_ = std::move(next);
        active_ = seen_;
    }
    return {};
}

std::shared_ptr<const FrameStyle> GraphicsPlan::style(const GraphicsProfile& profile) {
    if (!profile.postProcessing) return unfiltered_;
    if (!style_ || (!style_->graph && style_->effects.empty()) || profile.overrides.empty()) return style_;
    if (customized_ && applied_ == profile.overrides) return customized_;
    applied_ = profile.overrides;
    auto next = std::make_shared<FrameStyle>();
    next->background = style_->background;
    if (style_->graph) next->graph = filterGraph(*style_->graph, profile);
    for (const auto& effect : style_->effects) {
        const auto it = std::ranges::find(applied_, effect.name, &GraphicsProfile::Override::name);
        if (it != applied_.end() && !it->enabled) continue;
        auto& pass = next->effects.emplace_back(effect);
        if (it != applied_.end() && it->params) pass.params = *it->params;
    }
    customized_ = std::move(next);
    return customized_;
}

Status GraphicsPlan::refresh(const ResourceAccess& host, bool vulkan, ShaderLimits limits, const std::string& source) {
    const auto epoch = host.revision();
    if (epoch && epoch == checked_ && source_ == source && vulkan_ == vulkan && limits_ == limits) return {};
    auto result = load(host, vulkan, limits, source);
    checked_ = result ? epoch : 0;
    if (result) {
        if (epoch) source_ = source;
        vulkan_ = vulkan;
        limits_ = limits;
        diagnostic_.clear();
        return {};
    }
    auto message = source + ": " + result.error();
    if (!active_ || vulkan_ != vulkan || limits_ != limits) return fail(std::move(message));
    if (diagnostic_ != message) {
        diagnostic_ = std::move(message);
        if (host.log) host.log(host.context, diagnostic_.c_str());
    }
    return {};
}

}
