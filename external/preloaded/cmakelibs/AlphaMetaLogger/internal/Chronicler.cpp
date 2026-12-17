#include "Chronicler.hpp"

namespace Alpha {

void Chronicler::write(MetaLogger::Level level, std::source_location loc,
                       std::string_view format, std::format_args args) const {
    sink_({level, loc.file_name(), loc.line(), loc.function_name(), std::vformat(format, args)});
}

}
