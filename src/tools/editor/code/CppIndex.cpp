#include "CppIndex.hpp"
#include <chrono>
#include <Alpha/Contracts/IO.hpp>
#include <set>

namespace Editor {
namespace {
namespace fs = std::filesystem;
constexpr std::size_t fileLimit = 1024 * 1024;
constexpr unsigned hitLimit = 256;

SemanticKind semantic(CodeKind kind) {
    switch (kind) {
    case CodeKind::Function: return SemanticKind::Function;
    case CodeKind::Method: return SemanticKind::Method;
    case CodeKind::Field: return SemanticKind::Property;
    case CodeKind::Variable: case CodeKind::Constant: return SemanticKind::Variable;
    case CodeKind::Parameter: return SemanticKind::Parameter;
    case CodeKind::Namespace: return SemanticKind::Namespace;
    case CodeKind::EnumMember: return SemanticKind::EnumMember;
    case CodeKind::Macro: return SemanticKind::Macro;
    case CodeKind::TypeParameter: return SemanticKind::TypeParameter;
    default: return SemanticKind::Type;
    }
}

std::string_view callee(std::string_view before) {
    unsigned depth{};
    for (auto at = before.size(), first = at > 4096 ? at - 4096 : 0; at > first;) {
        const auto c = before[--at];
        if (c == ';') break;
        if (c == ')') ++depth;
        if (c != '(') continue;
        if (depth) { --depth; continue; }
        const auto last = before.find_last_not_of(" \t\r\n", at ? at - 1 : at);
        if (!at || last == before.npos) return {};
        const auto name = before.find_last_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_", last) + 1;
        return before.substr(name, last + 1 - name);
    }
    return {};
}
}

std::string CppIndex::Source::detail(const CppSymbols::Token& token) const {
    auto begin = text.rfind('\n', token.begin) + 1;
    begin = std::max(begin, token.begin > 120 ? token.begin - 120u : std::size_t{});
    auto continuation = [&](std::size_t pos) {
        return pos < text.size() && (static_cast<unsigned char>(text[pos]) & 0xc0) == 0x80;
    };
    while (begin < token.begin && continuation(begin)) ++begin;
    auto end = std::min(text.size(), begin + 320);
    while (end > begin && continuation(end)) --end;
    auto line = std::string_view(text).substr(begin, end - begin);
    line = line.substr(0, line.find_first_of("\r\n"));
    line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
    return std::string(line);
}

std::string_view CppIndex::status() const {
    if (search_) return "C++ / searching";
    return limited_ ? "C++ / partial index" : "C++ / built-in";
}

void CppIndex::retain(const std::vector<Path>& paths) {
    std::erase_if(documents_, [&](const auto& item) { return !std::ranges::contains(paths, item.first); });
    if (!documents_.contains(active_)) invalidate();
}

void CppIndex::sync(const Path& file, std::string_view text, bool active) {
    if (active) {
        invalidate();
        active_ = file;
        limited_ = false;
    }
    documents_.erase(file);
    if (text.size() > fileLimit) { limited_ = true; return; }
    if (!active) {
        std::size_t bytes = text.size();
        for (const auto& [path, doc] : documents_) if (path != active_) bytes += doc.text.size();
        if (documents_.size() >= 16 || bytes > fileLimit) { limited_ = true; return; }
    }
    const auto& symbols = documents_.try_emplace(file, text).first->second.symbols;
    limited_ |= symbols.limited;
    if (!active) return;
    auto& tokens = highlights_.emplace();
    for (const auto& token : symbols.tokens)
        if (token.kind != CodeKind::Unknown)
            tokens.push_back({token.begin, token.end, semantic(token.kind), false, true});
}

void CppIndex::cancel(LspAction action) {
    std::erase_if(replies_, [&](const Reply& r) { return r.action == action; });
    if (search_ && search_->reply.action == action) search_.reset();
}

void CppIndex::invalidate() {
    active_.clear();
    replies_.clear();
    search_.reset();
    highlights_.reset();
}

const std::vector<LspIssue>& CppIndex::diagnostics() const {
    static const std::vector<LspIssue> empty;
    const auto doc = documents_.find(active_);
    return doc == documents_.end() ? empty : doc->second.symbols.issues;
}

bool CppIndex::supports(LspAction action) {
    return action == LspAction::Definition || action == LspAction::References || action == LspAction::Completion ||
           action == LspAction::Hover || action == LspAction::Signature || action == LspAction::Semantic;
}

void CppIndex::Search::collect(const Path& file, const Source& source) {
    // Convert in source order, visiting each UTF-8 byte at most once.
    LspPosition pos{};
    unsigned cursor{};
    auto position = [&](unsigned end) {
        auto part = lspPosition(std::string_view(source.text).substr(cursor, end - cursor), end - cursor);
        pos.line += part.line;
        pos.character = part.line ? part.character : pos.character + part.character;
        cursor = end;
        return pos;
    };
    for (const auto& token : source.symbols.tokens) {
        if (reply.targets.size() >= hitLimit) break;
        if (reply.action == LspAction::Definition && token.kind == CodeKind::Unknown) continue;
        if (source.name(token) == name)
            reply.targets.push_back({file, {position(token.begin), position(token.end)}});
    }
}

void CppIndex::request(LspAction action, LspPosition at, std::string prefix) {
    cancel(action);
    Reply reply;
    reply.action = action;
    auto found = documents_.find(active_);
    if (!supports(action)) {
        reply.error = "This action requires an external C++ server (ALPHA_CLANGD)";
    } else if (found == documents_.end()) {
        reply.error = "No active C++ document";
    } else {
        const auto& doc = found->second;
        auto offset = lspOffset(doc.text, at);
        if (!offset) {
            reply.error = "Cursor outside the active C++ document";
            replies_.push_back(std::move(reply));
            return;
        }
        auto before = std::string_view(doc.text).substr(0, *offset);
        auto it = std::ranges::lower_bound(doc.symbols.tokens, *offset, {}, &CppSymbols::Token::end);
        std::string_view key;
        if (action == LspAction::Signature) key = callee(before);
        else if (it != doc.symbols.tokens.end() && it->begin <= *offset) key = doc.name(*it);
        if (action == LspAction::Definition || action == LspAction::References) {
            if (key.empty()) reply.error = "Place the cursor on a C++ identifier";
            else {
                auto& search = search_.emplace();
                search.reply.action = action;
                search.name = key;
                search.collect(active_, doc);
                for (const auto& [file, other] : documents_)
                    if (file != active_) search.collect(file, other);
                std::error_code ec;
                if (!root_.empty() && root_ != root_.root_path())
                    search.next = fs::recursive_directory_iterator(root_, fs::directory_options::skip_permission_denied, ec);
                return;
            }
        } else {
            std::set<std::string_view> seen;
            if (before.ends_with(prefix)) before.remove_suffix(prefix.size());
            const bool member = before.ends_with(".") || before.ends_with("->");
            auto offer = [&](const Source& source) {
                for (const auto& token : source.symbols.tokens) {
                    if (token.kind == CodeKind::Unknown) continue;
                    auto name = source.name(token);
                    if (action != LspAction::Completion) {
                        if (name == key) { reply.help = source.detail(token); break; }
                    } else {
                        if (member && token.kind != CodeKind::Method && token.kind != CodeKind::Field) continue;
                        if (name == prefix || !name.starts_with(prefix) || !seen.insert(name).second) continue;
                        reply.choices.push_back({std::string(name), source.detail(token), {}, {}, token.kind});
                        if (reply.choices.size() >= 48) break;
                    }
                }
            };
            offer(doc);
            for (const auto& [file, other] : documents_) {
                if (!reply.help.empty() || reply.choices.size() >= 48) break;
                if (file != active_) offer(other);
            }
        }
    }
    replies_.push_back(std::move(reply));
}

void CppIndex::advance() {
    using Clock = std::chrono::steady_clock;
    const auto until = Clock::now() + std::chrono::milliseconds(2);
    auto& s = *search_;
    std::error_code ec;
    while (s.next != fs::recursive_directory_iterator{}) {
        if (s.entries++ >= 2048 || s.files >= 256 || s.reply.targets.size() >= hitLimit) { limited_ = true; break; }
        const auto entry = *s.next;
        const auto& path = entry.path();
        const auto name = path.filename();
        const auto status = entry.symlink_status(ec);
        const bool skip = ec || fs::is_symlink(status) || name.native().starts_with('.') ||
            name == "external" || name == "assets" || name == "build" || name.generic_string().starts_with("build-");
        if (skip || s.next.depth() >= 16) s.next.disable_recursion_pending();
        s.next.increment(ec);
        if (!skip && fs::is_regular_file(status) && !documents_.contains(path) && lspLanguage(path) == LspLanguage::Cpp) {
            auto bytes = entry.file_size(ec);
            if (ec || bytes > fileLimit || s.bytes + bytes > 4 * fileLimit) { limited_ = true; continue; }
            s.bytes += bytes;
            ++s.files;
            Alpha::IO::InputFile input(path, Alpha::IO::binary);
            std::string text(bytes, '\0');
            if (input.read(text.data(), bytes) && text.contains(s.name) && !text.contains('\0')) {
                std::string_view view(text);
                if (view.starts_with("\xef\xbb\xbf")) view.remove_prefix(3);
                const Source disk(view);
                limited_ |= disk.symbols.limited;
                s.collect(path, disk);
            }
        }
        if (Clock::now() >= until) return;
    }
    replies_.push_back(std::move(s.reply));
    search_.reset();
}

std::optional<LspClient::Reply> CppIndex::poll() {
    if (replies_.empty() && search_) advance();
    if (replies_.empty()) return {};
    auto reply = std::move(replies_.front());
    replies_.pop_front();
    return reply;
}
}
