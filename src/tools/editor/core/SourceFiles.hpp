#pragma once
#include "CodeDocument.hpp"
#include "FileStamp.hpp"

namespace Editor {
template<class T>
concept DraftSource = requires(const T& source, const std::filesystem::path& path) {
    { source.draft(path) } -> std::same_as<const CodeDocument*>;
};

class SourceFiles {
    struct File {
        std::filesystem::path path;
        std::filesystem::file_time_type stamp;
        unsigned revision{};
        bool editing{};
        std::string material;
        bool operator==(const File&) const = default;
    };
    std::vector<File> current_, pending_;

  public:
    void add(const std::filesystem::path& path, const DraftSource auto& source, bool optional = false, const std::string& material = {}) {
        std::error_code ec;
        const auto* draft = source.draft(path);
        auto stamp = draft ? std::filesystem::file_time_type{} : fileStamp(path, ec);
        if (!draft && optional && ec == std::errc::no_such_file_or_directory)
            return;
        pending_.push_back({path, stamp, draft ? draft->history().head() : 0, draft != nullptr, material});
    }
    bool changed() {
        const bool different = pending_ != current_;
        pending_.swap(current_);
        pending_.clear();
        return different;
    }
    size_t size() const { return current_.size(); }
    bool empty() const { return current_.empty(); }
    Status load(const DraftSource auto& source, auto&& open) const {
        for (const auto& file : current_) {
            auto invoke = [&](const auto& source) {
                if constexpr (requires { open(source, file.material); })
                    return open(source, file.material);
                else
                    return open(source);
            };
            auto result = [&]() -> Status {
                if (file.editing) {
                    auto* draft = source.draft(file.path);
                    if (!draft || draft->history().head() != file.revision)
                        return fail("Document changed while loading");
                    return invoke(draft->text);
                }
                auto bytes = readDocumentFile(file.path);
                if (!bytes)
                    return fail(bytes.error());
                return invoke(*bytes);
            }();
            if (!result)
                return fail(file.path.filename().string() + " - " + result.error());
        }
        return {};
    }
};

}
