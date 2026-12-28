#pragma once
#include "LspTypes.hpp"
#include <Alpha/Json/Json.hpp>
#include <map>
#include <vector>

namespace Editor::Lsp {
using namespace Alpha::Json;
using Versions = std::map<std::filesystem::path, unsigned>;
std::string uri(const std::filesystem::path& file);
std::filesystem::path path(std::string_view uri);
const Value& field(const Value& v, std::string_view key);
const Array& list(const Value& v);
std::string_view str(const Value& v);
int number(const Value& v, int fallback = -1);
Object position(LspPosition p);
Object change(std::string_view previous, std::string_view current);
Object initialize(const std::filesystem::path& root);
Value configuration(const Value& items, const Object& settings);
std::string help(const Value& result, bool signature);
std::vector<LspLocation> locations(const Value& result);
std::optional<std::vector<LspLocation>> locationBatches(std::string_view packet, int id);
std::vector<LspIssue> issues(const Value& result);
std::vector<CodeSuggestion> completions(const Value& result, std::string_view prefix = {});
std::vector<LspEdit> edits(const Value& result, const Versions& versions);
std::vector<LspEdit> formatting(const Value& result);
std::vector<CodeFix> fixes(const Value& result, const Versions& versions);
std::vector<TypeHint> typeHints(const Value& result);
Object fixContext(LspPosition at, std::span<const LspIssue> issues);
}
