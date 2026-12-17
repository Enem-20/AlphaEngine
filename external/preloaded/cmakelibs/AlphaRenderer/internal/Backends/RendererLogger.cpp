#include "RendererLogger.hpp"

#include <Alpha/MetaLogger/Chronicler.hpp>
#include <Logger.hpp>
#include <string>

namespace Alpha::Logger {

Chronicler* getChronicler() {
    static constinit Chronicler logger([](const MetaLogger::Message& message) {
        if (message.level == MetaLogger::Level::Scribe) return;
        if (const auto* host = Engine::RendererLogScope::current)
            host->log(host->context, std::string(message.text).c_str());
    });
    return &logger;
}

}
