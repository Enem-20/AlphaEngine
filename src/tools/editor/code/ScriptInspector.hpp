#pragma once
#include "EditorProject.hpp"

#include "DocumentSession.hpp"
#include "Surface.hpp"
#include "TextInput.hpp"
#include "JsonMenu.hpp"
#include "CodeSearch.hpp"
#include "CodeDiagnostics.hpp"
#include "CodeViewport.hpp"
#include "ContextMenu.hpp"
#include "ScriptBrowser.hpp"
#include "LanguagePanel.hpp"
#include "LspEdits.hpp"
#include "CodeNavigation.hpp"
#include "HeaderNavigation.hpp"
#include "SymbolNavigation.hpp"
#include "SymbolRename.hpp"

namespace Editor {
class ScriptInspector {
    using Path = std::filesystem::path;
    static bool containsPath(const Path& parent, const Path& path) {
        auto relative = path.lexically_relative(parent);
        return !relative.empty() && *relative.begin() != "..";
    }
    DocumentSession session_;
    bool singleFile_{};
    auto& doc(this auto& self) { return self.session_.current(); }
    CodeSearch search_;
    using Cmd = EditorCommand;
    using Menu = ContextMenu<Cmd>;
    Menu context_;
    CodeViewport viewport_;
    ScriptBrowser browser_;
    CodeServices services_;
    LanguagePanel language_;
    LspEdits edits_;
    CodeNavigation navigation_;
    SymbolNavigation symbols_{CrossSymbols::shared()};
    SymbolRename rename_;
    void cancelQuery() {
        symbols_.cancel();
        rename_.cancel();
        services_.cancel();
    }
    void changed(std::size_t count, Status result) {
        if (!result) return language_.message(result.error());
        menu_.reveal();
        viewport_.reveal = true;
        language_.message(std::to_string(count) + " edits   Ctrl+S Save   Ctrl+Z Undo");
    }
    void apply(std::vector<LspEdit>& edits, LspEdits::Operation operation) {
        if (edits.empty()) return language_.message("Already formatted");
        if (!finishField()) return;
        if (std::ranges::none_of(edits, [&](auto& edit) { return edit.path == doc().path; }))
            return language_.message("Action does not edit the active document");
        changed(edits.size(), edits_.apply(session_, Editor::project.root, edits, {}, [](const Path& path) {
            return HeaderNavigation::access(path) == HeaderNavigation::Access::Editable;
        }, operation));
    }
    void submit() {
        if (auto fix = language_.takeFix()) return apply(fix->edits, LspEdits::Operation::Fix);
        auto& symbols = CrossSymbols::shared();
        if (language_.pendingRename() && symbols.busy() && !symbols.snapshot()) return;
        if (!language_.takeRename()) return;
        auto hit = symbols_.atCaret(doc());
        if (hit && !IndexedRename::supported(*hit)) hit.reset();
        if (language_.indexed() && !hit) return language_.message("No indexed symbol here");
        if (auto status = rename_.start(session_, services_, symbols.snapshot(), hit ? &*hit : nullptr,
                                        language_.original(), language_.requested()); !status)
            language_.message(status.error());
    }
    auto place() const { return CodeNavigation::capture(doc(), viewport_); }
    void navigate(const LspLocation& target) {
        auto before = place();
        if (target.path != doc().path && !load(target.path)) return language_.message(info);
        auto start = lspOffset(doc().text, target.range.start);
        auto end = lspOffset(doc().text, target.range.end);
        if (!start || !end) language_.message("Location changed. Search again.");
        else selectText(*start, *end);
        navigation_.record(std::move(before), doc());
        search_.close();
    }
    void openHeader(IncludeDirective include) {
        auto file = HeaderNavigation::resolve(doc().path, include);
        if (file.empty()) {
            info = "Header not found: " + std::string(include.path);
            return language_.message(info);
        }
        navigate({std::move(file), {}});
    }
    void showLocations(LspAction action, std::vector<LspLocation> targets) {
        if (targets.empty()) language_.message("No locations found");
        else if (action == LspAction::Definition && targets.size() == 1) {
            language_.clear();
            navigate(targets.front());
        } else language_.locations(std::move(targets));
    }
    void resolveSymbols() {
        symbols_.poll(doc(), [&](auto action, auto targets, bool identifier) {
            if (identifier && action == LspAction::References && services_.canNavigate())
                services_.request(action, doc());
            showLocations(action, std::move(targets));
        }, [&](auto action) {
            if (services_.canNavigate()) services_.request(action, doc());
            else language_.message("No indexed symbol here");
        });
    }
    void receive(LspClient::Reply reply) {
        if (language_.hasLocations()) {
            if (reply.action == LspAction::References) return language_.mergeLocations(std::move(reply.targets));
            if (!reply.error.empty()) return;
        }
        if (!reply.error.empty()) {
            rename_.cancel();
            return language_.message(std::move(reply.error));
        }
        if (reply.action == LspAction::Format) return apply(reply.edits, LspEdits::Operation::Format);
        if (reply.action == LspAction::QuickFix) return language_.fixes(doc(), std::move(reply.fixes));
        if (reply.action == LspAction::Rename) {
            if (!finishField()) return rename_.cancel();
            auto result = rename_.finish(session_, CrossSymbols::shared(), reply.edits);
            changed(reply.edits.size(), std::move(result));
        } else showLocations(reply.action, std::move(reply.targets));
    }
    static bool writes(Cmd command) {
        return command == Cmd::Cut || command == Cmd::Paste || command == Cmd::Replace ||
               command == Cmd::Save || command == Cmd::Undo || command == Cmd::Redo ||
               command == Cmd::Complete || command == Cmd::RenameSymbol || command == Cmd::QuickFix ||
               command == Cmd::FormatDocument;
    }
    auto actions() const {
        const bool writable = editable();
        std::array<Menu::Item, std::size(EditorKeys::editing) + 8> items{};
        bool selection = doc().anchor != doc().cursor;
        for (size_t i = 0; i < std::size(EditorKeys::editing); ++i) {
            const auto& action = EditorKeys::editing[i];
            items[i] = {action.title, action.shortcut, action.command,
                        (!action.selection || selection) && (writable || !writes(action.command))};
        }
        auto next = std::size(EditorKeys::editing);
        const bool enabled = services_.canNavigate() && !services_.localCpp();
        const bool cross = symbols_.atCaret(doc()).has_value() || CrossSymbols::shared().busy();
        const bool lookup = services_.canNavigate() || cross;
        items[next++] = {"Go to definition", "F12", Cmd::Definition, lookup || doc().includeAt(doc().cursor).has_value()};
        items[next++] = {"Find references", "Shift+F12", Cmd::References, lookup};
        items[next++] = {"Rename symbol", "F2", Cmd::RenameSymbol, (enabled || cross) && writable};
        items[next++] = {"Quick fix", "Ctrl+.", Cmd::QuickFix, enabled && writable};
        items[next++] = {"Format document", "Shift+Alt+F", Cmd::FormatDocument, enabled && writable};
        items[next++] = {services_.hintsEnabled() ? "Hide type hints" : "Show type hints", "", Cmd::InlayHints, enabled};
        items[next++] = {"Go back", "Alt+Left", Cmd::NavigateBack, canTravel(false)};
        items[next] = {"Go forward", "Alt+Right", Cmd::NavigateForward, canTravel(true)};
        if (singleFile_)
            for (size_t i = std::size(EditorKeys::editing); i < items.size(); ++i) items[i].enabled = false;
        return items;
    }
    void runAction(Cmd command, Alpha::Engine::Window* window) {
        if (command == Cmd::None) return;
        if (singleFile_ && (command == Cmd::Definition || command == Cmd::References || command == Cmd::RenameSymbol ||
                            command == Cmd::QuickFix || command == Cmd::FormatDocument || command == Cmd::InlayHints))
            return;
        if (writes(command) && !editable()) {
            info = doc().readOnlyReason();
            return;
        }
        symbols_.cancel();
        if (command != Cmd::Definition && command != Cmd::NavigateBack && command != Cmd::NavigateForward)
            viewport_.reveal = true;
        auto& d = doc();
        switch (command) {
        case Cmd::Find:
        case Cmd::Replace:
        case Cmd::GoToLine:
            search_.open(d, command);
            break;
        case Cmd::Save:
            save();
            break;
        case Cmd::Complete:
            d.suggest(true);
            services_.request(LspAction::Completion, d);
            break;
        case Cmd::Undo:
        case Cmd::Redo:
            undo(command == Cmd::Redo);
            break;
        case Cmd::InlayHints:
            if (!services_.toggleHints()) language_.message("Type hints unavailable");
            break;
        case Cmd::QuickFix:
        case Cmd::FormatDocument:
            cancelQuery();
            language_.clear();
            d.choices.clear();
            search_.close();
            if (!services_.canNavigate()) return language_.message("Enable LSP for supported files up to 1 MiB");
            services_.request(command == Cmd::QuickFix ? LspAction::QuickFix : LspAction::Format, d);
            break;
        case Cmd::Definition:
        case Cmd::References:
        case Cmd::RenameSymbol:
            d.choices.clear();
            search_.close();
            cancelQuery();
            if (command == Cmd::Definition)
                if (auto include = d.includeAt(d.cursor)) return openHeader(*include);
            language_.clear();
            CrossSymbols::shared().observe(session_);
            if (command == Cmd::RenameSymbol) {
                auto hit = symbols_.atCaret(d);
                const bool literal = d.isJson() ||
                    d.lexicalColor(d.cursor < d.text.size() ? d.cursor : d.prev(d.cursor)) == Palette::codeString;
                if (hit && IndexedRename::supported(*hit)) language_.rename(d, hit->name);
                else if (literal && hit) return language_.message("Rename this asset from the Project view");
                else if (literal) language_.rename(d, CodeServices::symbol(d));
                else language_.rename(d);
                CrossSymbols::shared().rescan();
                return;
            }
            symbols_.request(d, command == Cmd::Definition ? LspAction::Definition : LspAction::References);
            resolveSymbols();
            break;
        case Cmd::NavigateBack:
        case Cmd::NavigateForward:
            travel(command == Cmd::NavigateForward);
            break;
        default:
            if (auto status = TextInput::execute(d, command, window); !status) info = status.error();
            break;
        }
    }
    CodeDiagnostics diagnostics_;
    JsonMenu menu_;
    bool showMenu_{}, discard_{};
    bool json() const { return doc().path.extension() == ".json"; }
    bool menu() const { return showMenu_ && json(); }
    void mode(bool fields) {
        context_.close();
        if (!menu_.finish(doc())) return;
        search_.close();
        showMenu_ = fields;
        menu_.reveal();
        viewport_.reveal = true;
        viewport_.drag = false;
        doc().choices.clear();
    }
    void key(TextInput::KeyEvent e, Alpha::Engine::Window* window) {
        bool ctrl = e.mod & Alpha::Engine::KeyModifier::Control, shift = e.mod & Alpha::Engine::KeyModifier::Shift;
        auto& d = doc();
        auto code = e.scancode;
        using Key = Alpha::Engine::Key;
        if (code == Key::F12) return runAction(shift ? Cmd::References : Cmd::Definition, window);
        viewport_.reveal = true;
        if (code == Key::F2) return runAction(Cmd::RenameSymbol, window);
        if (ctrl && code == Key::Period) return runAction(Cmd::QuickFix, window);
        if (shift && (e.mod & Alpha::Engine::KeyModifier::Alt) && code == Key::F)
            return runAction(Cmd::FormatDocument, window);
        if (ctrl && shift && code == Key::Space) return services_.request(LspAction::Signature, d);
        if (ctrl) {
            if (auto command = EditorKeys::edit(code, e.mod); command != Cmd::None) runAction(command, window);
            else if (auto status = TextInput::edit(d, e, window); !status) info = status.error();
            return;
        }
        if (!d.choices.empty()) {
            int count = int(d.choices.size());
            if (code == Alpha::Engine::Key::Up) {
                d.choice = (d.choice + count - 1) % count;
                return;
            }
            if (code == Alpha::Engine::Key::Down) {
                d.choice = (d.choice + 1) % count;
                return;
            }
            if (code == Alpha::Engine::Key::Escape) {
                d.choices.clear();
                return;
            }
            if ((code == Alpha::Engine::Key::Tab && !shift) || code == Alpha::Engine::Key::Enter) {
                d.accept();
                return;
            }
        }
        switch (code) {
        case Alpha::Engine::Key::Up:
            viewport_.vertical(d, -1, shift);
            break;
        case Alpha::Engine::Key::Down:
            viewport_.vertical(d, 1, shift);
            break;
        case Alpha::Engine::Key::PageUp:
        case Alpha::Engine::Key::PageDown:
            viewport_.vertical(d, code == Alpha::Engine::Key::PageUp ? -viewport_.pageRows : viewport_.pageRows, shift);
            break;
        case Alpha::Engine::Key::Tab:
            d.indent(shift);
            break;
        case Alpha::Engine::Key::Enter:
        case Alpha::Engine::Key::NumpadEnter:
            d.newline();
            break;
        default:
            if (auto status = TextInput::edit(d, e, window); !status) info = status.error();
        }
    }

  public:
    void input(const TextInput::Input& event, Alpha::Engine::Window* window = nullptr) {
        using Key = Alpha::Engine::Key;
        const auto keyCode = event.key.scancode;
        // Pressing Ctrl over a scrolled view must not reveal the off-screen caret.
        if (keyCode >= Key::LeftCtrl && keyCode <= Key::RightSuper) return;
        if ((keyCode == Key::Left || keyCode == Key::Right) && (event.key.mod & Alpha::Engine::KeyModifier::Alt))
            return travel(keyCode == Key::Right);
        viewport_.hideSignature = keyCode == Key::Escape;
        symbols_.cancel();
        if (context_.active()) {
            auto code = event.key.scancode;
            if (code == Alpha::Engine::Key::Up || code == Alpha::Engine::Key::Down || code == Alpha::Engine::Key::Escape ||
                code == Alpha::Engine::Key::Enter || code == Alpha::Engine::Key::NumpadEnter) {
                auto move = code == Alpha::Engine::Key::Up       ? MenuKey::Up
                            : code == Alpha::Engine::Key::Down   ? MenuKey::Down
                            : code == Alpha::Engine::Key::Escape ? MenuKey::Cancel
                                                          : MenuKey::Accept;
                runAction(context_.key(move, actions()), window);
                return;
            }
            context_.close();
        }
        if (discard_) {
            discard_ = false;
            info.clear();
            if (event.key.scancode == Alpha::Engine::Key::Escape) return;
        }
        if (event.key.scancode == Alpha::Engine::Key::Escape) cancelQuery();
        if (language_.input(event, window, doc())) return submit();
        if (event.key.scancode == Alpha::Engine::Key::Escape && !search_.active() && doc().choices.empty())
            viewport_.issues.close();
        if (menu()) {
            auto code = event.key.scancode;
            bool ctrl = event.key.mod & Alpha::Engine::KeyModifier::Control;
            if (ctrl && code == Alpha::Engine::Key::S) save();
            else if (ctrl && (code == Alpha::Engine::Key::Z || code == Alpha::Engine::Key::Y) && !menu_.dirty())
                undo(code == Alpha::Engine::Key::Y || (event.key.mod & Alpha::Engine::KeyModifier::Shift));
            else menu_.input(doc(), event, window);
        } else if (handleSearch(event, window)) {
            viewport_.reveal = true;
        } else if (event.text.empty()) key(event.key, window);
        else if (editable()) {
            doc().replace(CodeDocument::normalize(event.text));
            doc().suggest();
            services_.typed(doc(), event.text.back());
            viewport_.reveal = true;
        } else info = doc().readOnlyReason();
    }

  private:
    bool handleSearch(const TextInput::Input& event, Alpha::Engine::Window* window) {
        using Key = Alpha::Engine::Key;
        const auto key = event.key.scancode;
        if (key != Key::F3 && !(search_.active() && (key == Key::Enter || key == Key::NumpadEnter)))
            return search_.handle(doc(), event, window);
        auto previous = place();
        const auto version = doc().history().head();
        if (!search_.handle(doc(), event, window)) return false;
        if (version == doc().history().head()) navigation_.record(std::move(previous), doc());
        return true;
    }
    void show(Status result, std::string success) { info = result ? std::move(success) : result.error(); }
    void open(const Path& file, bool cycle = false) {
        auto previous = place();
        if (load(file, cycle)) navigation_.record(std::move(previous), doc());
    }
    bool load(const Path& file, bool cycle = false) {
        if (singleFile_ && !doc().path.empty() && file != doc().path) return false;
        const auto access = HeaderNavigation::access(file);
        if (access != HeaderNavigation::Access::ReadOnly && !session_.permits(file)) {
            info = "Stop Play to open this file";
            return false;
        }
        if (access == HeaderNavigation::Access::Denied && !session_.draft(file)) {
            info = "File missing or outside the project, SDK and system include directories";
            return false;
        }
        context_.close();
        if (!finishField()) return false;
        language_.clear();
        cancelQuery();
        if (file == doc().path && dirty()) {
            search_.close();
            active = true;
            return true;
        }
        if (auto status = session_.open(file, cycle); !status) {
            info = status.error();
            return false;
        }
        if (access != HeaderNavigation::Access::Denied)
            doc().readOnly = access == HeaderNavigation::Access::ReadOnly;
        browser_.reveal(doc().path);
        if (!singleFile_) {
            services_.observe(session_);
            CrossSymbols::shared().observe(session_);
        }
        search_.close();
        diagnostics_ = {};
        active = true;
        viewport_.first = viewport_.left = 0;
        viewport_.hideSignature = false;
        viewport_.issues.close();
        viewport_.resetWrap();
        discard_ = viewport_.drag = false;
        menu_.reveal();
        viewport_.reveal = true;
        info = "Ctrl+F Find   Ctrl+H Replace   Ctrl+G Line";
        return true;
    }
    void discard() {
        if (!discard_) {
            discard_ = true;
            info = "Discard current edits and revert linked renames? Click Confirm or press Esc";
            return;
        }
        if (auto status = session_.reload(); !status) {
            info = status.error();
            return;
        }
        menu_ = {};
        menu_.reveal();
        viewport_.reveal = true;
        discard_ = false;
        info = "Reloaded from disk";
    }

  public:
    bool active{}, wide{}, scripts{};
    void limitWrites(bool (*filter)(const Path&)) { session_.limitWrites(filter); }
    void onSaved(DocumentWriter::Saved saved) { session_.onSaved(std::move(saved)); }
    // An asset studio owns one file. Project-wide navigation and refactors belong to the workspace.
    void singleFile(DocumentWriter::Validate validate, const ProjectFiles* provider = nullptr) {
        session_.current().provider = provider;
        singleFile_ = true;
        session_.validateSave(std::move(validate));
    }
    std::string info;
    bool canTravel(bool forward) const { return active && navigation_.available(forward); }
    void travel(bool forward) {
        if (!canTravel(forward) || !finishField()) return;
        navigation_.travel(forward, place(), [&](const CodeNavigation::Place& target) {
            if (target.path != doc().path && !load(target.path)) return false;
            mode(false);
            language_.clear();
            cancelQuery();
            target.restore(doc(), viewport_);
            return true;
        });
    }
    bool editable() const { return doc().editable(); }
    bool dirty() const { return doc().dirty() || menu_.dirty(); }
    bool modified(const Path& path) const {
        if (!doc().path.empty() && containsPath(path, doc().path) && dirty()) return true;
        return session_.modifiedUnder(path);
    }
    Status fileMoved(const Path& source, const Path& target) {
        if (auto status = session_.relocate(source, target); !status) return status;
        navigation_.relocate([&](const Path& path) {
            if (!containsPath(source, path)) return path;
            return path == source ? target : target / path.lexically_relative(source);
        });
        return {};
    }
    void acceptRelocation(auto&& destination, std::span<const ProjectChange> changes) {
        session_.acceptRelocation(destination, changes);
        navigation_.relocate(destination);
        menu_.reveal();
        viewport_.reveal = true;
    }
    Status fileRemoved(const Path& path) {
        const bool current = !doc().path.empty() && containsPath(path, doc().path);
        if (current)
            hide();
        if (auto status = session_.forget(path); !status)
            return status;
        navigation_.relocate([&](const Path& entry) { return containsPath(path, entry) ? Path{} : entry; });
        if (current) {
            active = false;
            search_.close();
            diagnostics_ = {};
            menu_ = {};
            menu_.reveal();
            showMenu_ = discard_ = false;
        }
        return {};
    }
    bool pending() const { return dirty() || session_.pending(); }
    bool saveAll(std::string_view message = "All assets saved") {
        if (!finishField()) return false;
        Path failed;
        if (auto result = session_.saveAll(failed); !result) {
            open(failed);
            info = failed.filename().string() + " / " + result.error();
            return false;
        }
        info = message;
        return true;
    }
    void cycle(bool reverse) {
        if (!active && !doc().path.empty()) open(doc().path);
        else if (auto next = session_.next(reverse); !next.empty()) open(next, !reverse);
    }
    bool finishField() {
        if (menu_.finish(doc())) return true;
        if (!editable()) info = doc().readOnlyReason();
        return false;
    }
    bool press() { return menu_.press(doc()); }
    void hide() {
        context_.close();
        if (!finishField()) return;
        menu_.cancel();
        symbols_.cancel();
        rename_.cancel();
        services_.close();
        language_.clear();
        search_.close();
        discard_ = false;
        active = false;
    }
    void save() {
        discard_ = false;
        if (!editable()) {
            info = doc().readOnlyReason();
            return;
        }
        if (!finishField()) return;
        show(session_.save(), "Saved " + doc().path.filename().string());
    }
    void checkout(unsigned id) {
        if (doc().path.empty() || !editable()) return;
        language_.clear();
        cancelQuery();
        menu_.reveal();
        if (auto result = edits_.checkout(session_, id); !result) info = result.error();
        viewport_.reveal = true;
        active = true;
    }
    void selectText(std::size_t begin, std::size_t end, bool edit = false) {
        menu_.reveal(menu() && edit);
        doc().move(end);
        doc().move(begin, true);
        doc().choices.clear();
        viewport_.reveal = true;
    }
    void splice(std::size_t begin, std::size_t end, std::string text) {
        if (!editable()) return;
        selectText(begin, end);
        doc().replace(std::move(text));
        viewport_.reveal = true;
    }
    void commit(TextChange change, std::string label) {
        if (!editable() || change.empty()) return;
        menu_.reveal();
        doc().commit(std::move(change), std::move(label));
        viewport_.reveal = true;
    }
    void replaceAll(const std::string& text) {
        if (!editable() || doc().text == text) return;
        menu_.reveal();
        doc().move(0);
        doc().move(doc().text.size(), true);
        doc().replace(CodeDocument::normalize(text));
        viewport_.reveal = true;
    }
    void undo(bool redo) {
        if (!editable()) return;
        language_.clear();
        cancelQuery();
        menu_.reveal();
        if (auto result = edits_.undo(session_, redo); !result) info = result.error();
        viewport_.reveal = true;
    }
    const auto& files() { return browser_.files(); }
    unsigned filesRevision() const { return browser_.revision(); }
    void debugMarkers(DebugMarkers& markers) { viewport_.markers = &markers; }
    const CodeDocument& document() const { return doc(); }
    void browse(const Path& file, std::string_view query = {}, std::size_t offset = 0, SearchOptions options = {}) {
        auto previous = place();
        if (!load(file)) return;
        if (!query.empty()) revealMatch(offset, query, options);
        navigation_.record(std::move(previous), doc());
    }
    const auto& sources() const { return session_; }
    auto drafts() const { return session_.drafts(); }
    Status validateProjectChanges(std::span<const ProjectChange> changes, ProjectChangeDirection direction) {
        if (!finishField()) return fail("Finish editing the current field before replacing");
        return session_.validateProjectChanges(changes, direction);
    }
    void acceptProjectChanges(std::span<const ProjectChange> changes, ProjectChangeDirection direction) {
        session_.acceptProjectChanges(changes, direction);
        menu_.reveal();
        viewport_.reveal = true;
    }
    void revealMatch(std::size_t offset, std::string_view query, SearchOptions options = {}) {
        mode(false);
        search_.close();
        auto pattern = SearchPattern::compile(query, options);
        if (!pattern) {
            info = pattern.error();
            return;
        }
        std::optional<SearchSpan> closest;
        auto status = pattern->scan(doc().text, [&](SearchSpan span, auto) {
            if (!closest || span.begin >= offset) closest = span;
            return span.begin < offset;
        });
        if (!status || !closest) {
            info = status ? "File changed. Search again." : status.error();
            return;
        }
        selectText(closest->begin, closest->end);
    }
    void buildMessage(unsigned line, unsigned column, std::string_view message) {
        if (!line || line > unsigned(doc().lineCount())) return;
        mode(false);
        auto start = doc().lineStart(int(line) - 1);
        doc().move(doc().atColumn(start, int(std::min<unsigned>(column, 10000000)) - 1));
        diagnostics_.build(doc(), int(line) - 1, message);
    }
    void openSource(const Path& file, unsigned line = 0) {
        scripts = true;
        refresh();
        auto previous = place();
        if (!load(file)) return;
        if (line) {
            doc().move(doc().lineStart(int(std::min<unsigned>(line, doc().lineCount())) - 1));
            viewport_.reveal = true;
        }
        navigation_.record(std::move(previous), doc());
    }
    void refresh() { browser_.refresh(); }
    void refreshSymbols() { CrossSymbols::shared().refresh(); }
    void project(Surface& ui, int width, int top) {
        browser_.draw(
            ui, width, top, document().path, [&](const auto& path) { return modified(path); },
            [&](const auto& path) { open(path); }, info);
    }
    Status check(const Path& path) {
        if (auto result = writeDocumentFile(path, "local x = "); !result) return result;
        open(path);
        if (!active) return fail(info);
        doc().move(doc().text.size());
        this->input({{}, "But"}, nullptr);
        this->input({{Alpha::Engine::Key::Tab}, {}}, nullptr);
        if (doc().text != "local x = Button") return fail("Completion failed");
        hide();
        open(path);
        undo(false);
        if (doc().text != "local x = But") return fail("Undo failed");
        undo(true);
        save();
        auto saved = readDocumentFile(path);
        if (!saved || *saved != "local x = Button" || dirty()) return fail("Script save failed");
        doc().replace("{}");
        if (auto result = writeDocumentFile(path, "external"); !result) return result;
        if (session_.save()) return fail("Script conflict missed");
        undo(false);
        hide();
        auto json = path.parent_path() / "limits.json";
        if (auto result = writeDocumentFile(json, R"({"k\"ey" : ["text", -12.5e-3, true, false, null]})");
            !result)
            return result;
        open(json);
        if (!active) return fail(info);
        auto matches = [&](std::string_view token, unsigned color) {
            auto start = doc().text.find(token);
            auto end = start;
            return start != std::string::npos && doc().token(end, doc().text.size()) == color &&
                   end == start + token.size();
        };
        if (!matches(R"("k\"ey")", Palette::codeProperty) || !matches(R"("text")", Palette::codeString) ||
            !matches("-12.5e-3", Palette::codeNumber) || !matches("true", Palette::codeKeyword) || !matches("false", Palette::codeKeyword) ||
            !matches("null", Palette::codeKeyword))
            return fail("JSON highlighting failed");
        const auto original = doc().text;
        mode(true);
        if (!menu()) return fail("JSON menu could not open");
        mode(false);
        if (menu() || doc().text != original || dirty()) return fail("JSON mode switch changed document");
        CodeDiagnostics diagnostics;
        doc().move(doc().text.size());
        doc().replace("\n?");
        diagnostics.update(doc(), true);
        if (diagnostics.row() != 1) return fail("JSON diagnostic on wrong line");
        undo(false);
        diagnostics.update(doc(), true);
        if (!diagnostics.message().empty()) return fail("JSON diagnostic survived undo");
        doc().move(2);
        doc().replace("wid");
        auto draft = doc().text;
        open(path);
        if (doc().path != path || !modified(json)) return fail("Cannot leave modified asset");
        auto* inactive = sources().draft(json);
        if (!inactive || inactive->text != draft) return fail("Preview cannot access inactive draft");
        cycle(false);
        if (doc().path != json || doc().text != draft) return fail("Lost unsaved asset");
        undo(false);
        if (doc().text != original) return fail("Lost asset undo history");
        undo(true);
        doc().move(5);
        doc().suggest();
        if (doc().choices.size() != 1 || doc().choices.front() != "widgets")
            return fail("JSON completion failed");
        undo(false);
        hide();
        return JsonMenu::check();
    }
    void draw(Surface& ui, int right, Alpha::Engine::Window* window = nullptr) {
        auto& d = doc();
        const bool writable = editable();
        if (!writable) d.choices.clear();
        int w = ui.width - right;
        ui.fill({right, 40, w, ui.height - 63}, Palette::surface);
        ui.text({right + 10, 40, w - 183, 27},
                "Inspector    /    " + d.path.filename().string() + (dirty() ? " *" : "") +
                (writable ? "" : "  [read-only]"));
        if (!menu()) {
            if (ui.button({ui.width - 174, 43, 54, 22}, "Wrap", viewport_.wrap)) viewport_.toggleWrap();
            if (ui.button({ui.width - 116, 43, 44, 22}, "Find")) runAction(Cmd::Find, window);
            if (ui.button({ui.width - 70, 43, 64, 22}, "Replace", false, writable)) runAction(Cmd::Replace, window);
            if (ui.click({right, 40, w, 27})) viewport_.reveal = true;
        }
        if (ui.button({right + 6, 71, 56, 23}, "Save", false, writable && dirty())) save();
        if (ui.button({right + 65, 71, 56, 23}, "Undo", false, writable)) undo(false);
        if (ui.button({right + 124, 71, 56, 23}, "Redo", false, writable)) undo(true);
        if (ui.button({right + 183, 71, 65, 23}, dirty() ? (discard_ ? "Confirm" : "Discard") : "Reload")) {
            if (dirty()) discard();
            else open(d.path);
        } else if (ui.mouse.pressed) discard_ = false;
        int top = 100;
        if (!singleFile_) {
            CrossSymbols::shared().observe(session_);
            resolveSymbols();
            if (auto reply = services_.tick(session_)) receive(std::move(*reply));
            if (auto reply = rename_.poll(session_)) receive(std::move(*reply));
        }
        if (services_.supported()) {
            const auto y = w >= 303 ? 71 : top;
            if (ui.button({ui.width - 51, y, 45, 23}, services_.localCpp() ? "C++" : "LSP", services_.enabled())) {
                cancelQuery();
                language_.clear();
                services_.toggle();
            }
            if (y == top) top += 26;
        }
        if (json()) {
            bool compact = w < 384;
            int tabs = compact ? 97 : 71;
            int button = compact ? (w - 14) / 2 : 58;
            int left = compact ? right + 6 : ui.width - 2 * button - 8;
            if (ui.button({left, tabs, button, 23}, "JSON", !menu())) mode(false);
            if (ui.button({left + button + 2, tabs, button, 23}, "Menu", menu())) mode(true);
            if (compact) top += 26;
            if (menu()) {
                menu_.draw(ui, doc(), {right, top, w, std::max(1, ui.height - top - 48)}, info);
                return;
            }
        }
        std::optional<LspLocation> jump;
        language_.draw(ui, right, top, d, services_, jump, symbols_.pending() || rename_.busy());
        submit();
        if (jump) return navigate(*jump);
        std::optional<CodeNavigation::Place> before;
        if (ui.mouse.pressed && !ui.gestures.control && ui.hover({right, top, w, ui.height - top}))
            before = place();
        if (viewport_.draw(ui, d, right, top, info, search_, diagnostics_, context_, services_)) {
            runAction(Cmd::Definition, window);
            return;
        }
        if (before && (viewport_.reveal || std::abs(before->cursor.line - d.row(d.cursor)) >= 5))
            navigation_.record(std::move(*before), d);
        if (context_.active())
            runAction(context_.draw(ui, {right, top, w, ui.height - top - 48}, actions(), 258, 88), window);
    }
};
}
