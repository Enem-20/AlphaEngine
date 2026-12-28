#pragma once
#include <Alpha/Engine/Particles.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Json/Json.hpp>
#include <array>
#include <vector>

namespace Alpha::Engine {
struct ParticleFile {
    using Layers = std::vector<ParticleEmitter>;
    static constexpr unsigned maxLayers = 8;
    struct Field {
        const char* key;
        float ParticleEmitter::* value;
        float min, max;
    };
    static constexpr Field fields[]{{"rate", &ParticleEmitter::rate, 0, 300},
                                    {"life", &ParticleEmitter::life, .05f, 6},
                                    {"speed", &ParticleEmitter::speed, 0, 600},
                                    {"spread", &ParticleEmitter::spread, 0, 360},
                                    {"direction", &ParticleEmitter::direction, -180, 180},
                                    {"gravity", &ParticleEmitter::gravity, -600, 600},
                                    {"wind", &ParticleEmitter::wind, -500, 500},
                                    {"startSize", &ParticleEmitter::startSize, 0, 48},
                                    {"endSize", &ParticleEmitter::endSize, 0, 48},
                                    {"burst", &ParticleEmitter::burst, 0, 256}};
    static Result<Layers> parse(std::string_view bytes) {
        auto doc = Json::Codec{}.parse(bytes);
        if (!doc) return fail(doc.error());
        auto* member = doc->find("emitters");
        auto* array = member ? member->getIf<Json::Array>() : nullptr;
        if (!array || array->empty() || array->size() > maxLayers) return fail("Expected 1 to 8 emitters");
        Layers layers;
        for (const auto& item : *array) {
            auto& layer = layers.emplace_back();
            for (auto f : fields) {
                auto* raw = item.find(f.key);
                if (!raw) return fail(std::string("Missing particle field ") + f.key);
                double value;
                if (auto* n = raw->getIf<double>())
                    value = *n;
                else if (auto* n = raw->getIf<std::int64_t>())
                    value = double(*n);
                else
                    return fail(std::string("Expected number for ") + f.key);
                if (!(value >= double(f.min) - 1e-8 && value <= f.max))
                    return fail(std::string("Out of range: ") + f.key);
                layer.*f.value = float(value);
            }
            for (auto key : {"startColor", "endColor"}) {
                auto* raw = item.find(key);
                auto* rgb = raw ? raw->getIf<std::int64_t>() : nullptr;
                if (!rgb || *rgb < 0 || *rgb > 0xffffff) return fail("Expected RGB integer");
                (key[0] == 's' ? layer.startColor : layer.endColor) = unsigned(*rgb);
            }
        }
        return layers;
    }
    static Result<std::string> encode(const Layers& layers) {
        Json::Array items;
        for (const auto& layer : layers) {
            Json::Object item{{"startColor", layer.startColor}, {"endColor", layer.endColor}};
            for (auto f : fields)
                item[f.key] = layer.*f.value;
            items.emplace_back(std::move(item));
        }
        return Json::Codec{}.serialize(Json::Object{{"emitters", std::move(items)}});
    }
    static Result<Layers> load(const std::filesystem::path& file) {
        auto bytes = readDocumentFile(file);
        if (!bytes) return fail(bytes.error());
        return parse(*bytes);
    }
    static Result<Layers> load(auto& game, const std::string& path) {
        auto source = game.resources().readResource(path);
        if (!source) return fail(source.error());
        return parse(source->bytes);
    }
};
} // namespace Alpha::Engine
