#pragma once
#include "EditorProject.hpp"

#include "CodeDocument.hpp"
#include "Surface.hpp"
#include <SDL3/SDL.h>
#include "TextInput.hpp"
#include "JsonMenu.hpp"
#include "CodeSearch.hpp"
#include "CodeDiagnostics.hpp"

namespace Editor {
class ScriptInspector {
    using Path = std::filesystem::path;
    CodeDocument doc_;
    CodeSearch search_;
    CodeDiagnostics diagnostics_;
    int pageRows_{10};
    JsonMenu menu_;
    bool showMenu_{}, discard_{};
    bool json() const { return doc_.path.extension() == ".json"; }
    bool menu() const { return showMenu_ && json(); }
    void mode(bool fields) {
        if (!menu_.finish(doc_)) return;
        search_.close();
        showMenu_ = fields;
        menu_.reveal();
        reveal_ = true;
        drag_ = false;
        doc_.choices.clear();
    }
    std::vector<CodeDocument> recent_;
    std::vector<CodeDocument*> documents() {
        std::vector<CodeDocument*> docs{&doc_};
        for (auto& doc : recent_) docs.push_back(&doc);
        return docs;
    }
    static bool changed(const CodeDocument& doc) {
        return doc.history().head() != doc.history().saved() && doc.dirty();
    }
    std::vector<Path> files_;
    Path root_{Editor::project.root};
    int first_{}, left_{}, page_{};
    bool drag_{}, reveal_{};
    void key(SDL_KeyboardEvent e) {
        bool ctrl = e.mod & SDL_KMOD_CTRL, shift = e.mod & SDL_KMOD_SHIFT;
        auto& d = doc_;
        auto code = e.scancode;
        reveal_ = true;
        if (ctrl) {
            if (code == SDL_SCANCODE_S)
                save();
            else if (code == SDL_SCANCODE_SPACE)
                d.suggest(true);
            else
                TextInput::edit(d, e);
            return;
        }
        if (!d.choices.empty()) {
            int count = int(d.choices.size());
            if (code == SDL_SCANCODE_UP) {
                d.choice = (d.choice + count - 1) % count;
                return;
            }
            if (code == SDL_SCANCODE_DOWN) {
                d.choice = (d.choice + 1) % count;
                return;
            }
            if (code == SDL_SCANCODE_ESCAPE) {
                d.choices.clear();
                return;
            }
            if ((code == SDL_SCANCODE_TAB && !shift) || code == SDL_SCANCODE_RETURN) {
                d.accept();
                return;
            }
        }
        switch (code) {
        case SDL_SCANCODE_UP:
            d.vertical(-1, shift);
            break;
        case SDL_SCANCODE_DOWN:
            d.vertical(1, shift);
            break;
        case SDL_SCANCODE_PAGEUP:
        case SDL_SCANCODE_PAGEDOWN:
            d.vertical(code == SDL_SCANCODE_PAGEUP ? -pageRows_ : pageRows_, shift);
            break;
        case SDL_SCANCODE_TAB:
            d.indent(shift);
            break;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
            d.newline();
            break;
        default:
            TextInput::edit(d, e);
        }
    }

  public:
    void input(const TextInput::Input& event) {
        if (discard_) {
            discard_ = false;
            info.clear();
            if (event.key.scancode == SDL_SCANCODE_ESCAPE) return;
        }
        if (menu()) {
            auto code = event.key.scancode;
            bool ctrl = event.key.mod & SDL_KMOD_CTRL;
            if (ctrl && code == SDL_SCANCODE_S) save();
            else if (ctrl && (code == SDL_SCANCODE_Z || code == SDL_SCANCODE_Y) && !menu_.dirty())
                undo(code == SDL_SCANCODE_Y || (event.key.mod & SDL_KMOD_SHIFT));
            else menu_.input(doc_,event);
        } else if (search_.handle(doc_, event)) {
            reveal_ = true;
        } else if (event.text.empty())
            key(event.key);
        else {
            doc_.replace(CodeDocument::normalize(event.text));
            doc_.suggest();
            reveal_ = true;
        }
    }

  private:
    void show(Status result, std::string success) { info = result ? std::move(success) : result.error(); }
    void open(Path file, bool cycle = false) {
        if (!finishField()) return;
        if (file == doc_.path && dirty()) {
            search_.close();
            active = true;
            return;
        }
        if (file == doc_.path || doc_.path.empty()) {
            if (auto result = doc_.open(file); !result) {
                info = result.error();
                return;
            }
        } else {
            auto it = std::ranges::find(recent_, file, &CodeDocument::path);
            CodeDocument fresh;
            auto& next = it == recent_.end() ? fresh : *it;
            if (!next.dirty()) {
                if (auto result = next.open(file); !result) {
                    info = result.error();
                    return;
                }
            }
            std::swap(doc_, next);
            if (it == recent_.end()) {
                recent_.push_back(std::move(fresh));
                if (recent_.size() > 8) {
                    auto oldest = std::ranges::find_if(recent_, [](const auto& d) { return !d.dirty(); });
                    if (oldest != recent_.end()) recent_.erase(oldest);
                }
            } else if (cycle)
                std::rotate(recent_.begin(), it, it + 1);
            else
                std::rotate(it, it + 1, recent_.end());
        }
        search_.close();
        diagnostics_ = {};
        active = true;
        first_ = left_ = 0;
        discard_ = drag_ = false;
        menu_.reveal();
        reveal_ = true;
        info = "Ctrl+F Find   Ctrl+H Replace   Ctrl+G Line";
    }
    void discard() {
        if (!discard_) {
            discard_ = true;
            info = "Discard edits and reload from disk? Click Confirm or press Esc";
            return;
        }
        if (auto status = doc_.open(doc_.path, true); !status) {
            info = status.error();
            return;
        }
        menu_ = {};
        menu_.reveal();
        reveal_ = true;
        discard_ = false;
        info = "Reloaded from disk";
    }
    void line(Surface& ui, Box area, std::size_t pos) {
        auto& d = doc_;
        auto end = d.end(pos);
        int column = 0;
        while (pos < end && (column - left_) * 9 < area.w) {
            auto start = pos;
            auto color = d.token(pos, end);
            int x = area.x + (column - left_) * 9;
            if (d.text[start] == '\t') {
                column += 4;
                continue;
            }
            auto shown = start;
            while (start < pos) {
                if (column < left_)
                    shown = d.next(start);
                start = d.next(start);
                ++column;
            }
            if (shown == pos)
                continue;
            x = std::max(x, area.x);
            ui.text({x, area.y, area.x + area.w - x, area.h},
                    std::string_view(d.text).substr(shown, pos - shown), color, false, true);
        }
    }

  public:
    bool active{}, wide{}, scripts{};
    std::string info;
    bool dirty() const { return doc_.dirty() || menu_.dirty(); }
    bool modified(const Path& path) const {
        if (doc_.path == path) return dirty();
        auto it = std::ranges::find(recent_, path, &CodeDocument::path);
        return it != recent_.end() && changed(*it);
    }
    bool pending() const {
        return dirty() || std::ranges::any_of(recent_, changed);
    }
    bool saveAll() {
        if (!finishField()) return false;
        auto docs = documents();
        for (auto* d : docs) {
            if (!d->dirty()) continue;
            if (auto status = d->save(docs); !status) {
                auto message = d->path.filename().string() + " / " + status.error();
                open(d->path);
                info = std::move(message);
                return false;
            }
        }
        info = "All assets saved";
        return true;
    }
    void cycle(bool reverse) {
        if (!active && !doc_.path.empty()) open(doc_.path);
        else if (!recent_.empty()) open(reverse ? recent_.front().path : recent_.back().path, !reverse);
    }
    bool finishField() { return menu_.finish(doc_); }
    bool press() { return menu_.press(doc_); }
    void hide() {
        if (!finishField()) return;
        menu_.cancel();
        search_.close();
        discard_ = false;
        active = false;
    }
    void save() {
        discard_ = false;
        if (!finishField()) return;
        auto docs = documents();
        show(doc_.save(docs), "Saved " + doc_.path.filename().string());
    }
    void checkout(unsigned id) {
        if (doc_.path.empty())
            return;
        menu_.reveal();
        doc_.checkout(id);
        reveal_ = true;
        active = true;
    }
    void selectText(std::size_t begin, std::size_t end, bool edit=false) {
        menu_.reveal(menu() && edit);
        doc_.move(end);
        doc_.move(begin, true);
        doc_.choices.clear();
        reveal_ = true;
    }
    void splice(std::size_t begin, std::size_t end, std::string text) {
        selectText(begin, end);
        doc_.replace(std::move(text));
        reveal_ = true;
    }
    void replaceAll(const std::string& text) {
        if (doc_.text == text)
            return;
        menu_.reveal();
        doc_.move(0);
        doc_.move(doc_.text.size(), true);
        doc_.replace(CodeDocument::normalize(text));
        reveal_ = true;
    }
    void undo(bool redo) {
        menu_.reveal();
        doc_.undo(redo);
        reveal_ = true;
    }
    const auto& files() {
        if (files_.empty())
            refresh();
        return files_;
    }
    const CodeDocument& document() const { return doc_; }
    void browse(const Path& file) { open(file); }
    void buildMessage(unsigned line, unsigned column, std::string_view message) {
        if (!line || line > unsigned(doc_.lineCount())) return;
        mode(false);
        auto start = doc_.lineStart(int(line)-1);
        doc_.move(doc_.atColumn(start, int(std::min<unsigned>(column, 10000000)) - 1));
        diagnostics_.build(doc_, int(line)-1, message);
    }
    void openSource(const Path& file, unsigned line = 0) {
        scripts = true;
        refresh();
        open(file);
        if (active && doc_.path == file) {
            auto found = std::ranges::find(files_, file);
            if (found != files_.end())
                page_ = int(found - files_.begin());
            if (!line) return;
            doc_.move(doc_.lineStart(int(std::min<unsigned>(line, doc_.lineCount())) - 1));
            reveal_ = true;
        }
    }
    void refresh() {
        files_.clear();
        for (auto dir : {"src", "assets", "editor"}) {
            std::error_code ec;
            for (std::filesystem::recursive_directory_iterator i(root_ / dir, ec), end; !ec && i != end;
                 i.increment(ec)) {
                if (i->is_symlink(ec) || !i->is_regular_file(ec))
                    continue;
                auto ext = i->path().extension();
                if (ext == ".lua" || ext == ".slang" || ext == ".slangh" || ext == ".cpp" || ext == ".hpp" ||
                    ext == ".h" || ext == ".json" || ext == ".mat")
                    files_.push_back(i->path());
            }
        }
        for (auto name : {"limits.json", "settings.json"}) {
            std::error_code ec;
            auto path = root_ / name;
            if (std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec)))
                files_.push_back(path);
        }
        std::ranges::sort(files_);
    }
    void project(Surface& ui, int width, int top) {
        auto layout = root_ / "src/ui.lua";
        const Box hud{width - 62, ui.height - 48, 56, 22};
        if (ui.button(hud, "+ HUD")) {
            std::error_code ec;
            if (!std::filesystem::exists(layout, ec) && !ec) {
                auto result = writeDocumentFile(
                    layout, "ui:mount(Canvas{\n    referenceWidth=320,\n    referenceHeight=240,\n    "
                            "Label{x=12, y=12, text=\"Hello\"}\n})\n");
                if (!result) {
                    show(std::move(result), {});
                    return;
                }
            }
            refresh();
            open(layout);
        }
        int rows = std::max(1, (ui.height - top - 82) / 22);
        if (ui.click(hud))
            page_ = int(std::ranges::find(files_, layout) - files_.begin()) - rows + 1;
        page_ += ui.scroll({0, top, width, ui.height - top - 23});
        page_ = std::clamp(page_, 0, std::max(0, int(files_.size()) - rows));
        for (int i = page_; i < std::min(int(files_.size()), page_ + rows); ++i) {
            Box row{4, top + 30 + (i - page_) * 22, width - 8, 22};
            bool selected = files_[i] == doc_.path;
            if (selected || ui.hover(row))
                ui.fill(row, selected ? 0x325c87 : 0x444444);
            ui.text({10, row.y, width - 16, 22},
                    files_[i].lexically_relative(root_).generic_string() + (modified(files_[i]) ? " *" : ""));
            if (ui.click(row))
                open(files_[i]);
        }
        if (ui.button({5, ui.height - 48, 64, 22}, "Refresh"))
            refresh();
        if (int(files_.size()) > rows) {
            const int page = std::min(49, (width - 135) / 2);
            if (ui.button({72, ui.height - 48, page - 3, 22}, page < 44 ? "<" : "Prev"))
                page_ -= rows;
            if (ui.button({72 + page, ui.height - 48, page - 3, 22}, page < 44 ? ">" : "Next"))
                page_ += rows;
        }
    }

    Status check(const Path& path) {
        if (auto result = writeDocumentFile(path, "local x = "); !result)
            return result;
        open(path);
        if (!active)
            return fail(info);
        doc_.move(doc_.text.size());
        TextInput input;
        SDL_Event event{};
        event.type = SDL_EVENT_TEXT_INPUT;
        event.text.text = "But";
        TextInput::capture(&input, &event);
        event.key = {};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.scancode = SDL_SCANCODE_TAB;
        TextInput::capture(&input, &event);
        for (const auto& item : input.take()) this->input(item);
        if (doc_.text != "local x = Button")
            return fail("Completion failed");
        hide();
        open(path);
        undo(false);
        if (doc_.text != "local x = But")
            return fail("Undo failed");
        undo(true);
        save();
        auto saved = readDocumentFile(path);
        if (!saved || *saved != "local x = Button" || dirty())
            return fail("Script save failed");
        doc_.replace("{}");
        if (auto result = writeDocumentFile(path, "external"); !result)
            return result;
        if (doc_.save())
            return fail("Script conflict missed");
        undo(false);
        hide();
        auto json = path.parent_path() / "limits.json";
        if (auto result = writeDocumentFile(json, R"({"k\"ey" : ["text", -12.5e-3, true, false, null]})");
            !result)
            return result;
        open(json);
        if (!active)
            return fail(info);
        auto matches = [&](std::string_view token, unsigned color) {
            auto start = doc_.text.find(token);
            auto end = start;
            return start != std::string::npos && doc_.token(end, doc_.text.size()) == color &&
                   end == start + token.size();
        };
        if (!matches(R"("k\"ey")", 0x9cdcfe) || !matches(R"("text")", 0xe6ac88) ||
            !matches("-12.5e-3", 0xb7d69a) || !matches("true", 0x84b9ed) || !matches("false", 0x84b9ed) ||
            !matches("null", 0x84b9ed))
            return fail("JSON highlighting failed");
        const auto original = doc_.text;
        doc_.move(2);
        doc_.replace("wid");
        auto draft = doc_.text;
        open(path);
        if (doc_.path != path || !modified(json)) return fail("Cannot leave modified asset");
        cycle(false);
        if (doc_.path != json || doc_.text != draft) return fail("Lost unsaved asset");
        undo(false);
        if (doc_.text != original) return fail("Lost asset undo history");
        undo(true);
        doc_.move(5);
        doc_.suggest();
        if (doc_.choices.size() != 1 || doc_.choices.front() != "widgets")
            return fail("JSON completion failed");
        undo(false);
        hide();
        return JsonMenu::check();
    }
    void draw(Surface& ui, int right) {
        auto& d = doc_;
        int w = ui.width - right, h = ui.height - 63;
        ui.fill({right, 40, w, h}, 0x282828);
        ui.text({right + 10, 40, w - 125, 27},
                "Inspector    /    " + d.path.filename().string() + (dirty() ? " *" : ""));
        if (!menu()) {
            if (ui.button({ui.width-116,43,44,22}, "Find")) search_.open(d, SDL_SCANCODE_F);
            if (ui.button({ui.width-70,43,64,22}, "Replace")) search_.open(d, SDL_SCANCODE_H);
            if (ui.mouse.pressed && ui.mouse.y < 67) reveal_ = true;
        }
        if (ui.button({right + 6, 71, 56, 23}, "Save", false, dirty()))
            save();
        if (ui.button({right + 65, 71, 56, 23}, "Undo"))
            undo(false);
        if (ui.button({right + 124, 71, 56, 23}, "Redo"))
            undo(true);
        if (ui.button({right + 183, 71, 65, 23}, dirty() ? (discard_ ? "Confirm" : "Discard") : "Reload")) {
            if (dirty()) discard();
            else open(d.path);
        } else if (ui.mouse.pressed) discard_ = false;
        int top = 100;
        if (json()) {
            bool compact = w < 384;
            int tabs = compact ? 97 : 71;
            int button = compact ? (w-14)/2 : 58;
            int left = compact ? right+6 : ui.width-2*button-8;
            if (ui.button({left,tabs,button,23},"JSON",!menu())) mode(false);
            if (ui.button({left+button+2,tabs,button,23},"Menu",menu())) mode(true);
            if (compact) top += 26;
            if (menu()) {
                menu_.draw(ui,doc_,{right,top,w,std::max(1,ui.height-top-48)},info);
                return;
            }
        }
        top = search_.draw(ui, d, right, top, reveal_);
        diagnostics_.update(d);
        const auto& issue = diagnostics_.message();
        if (!issue.empty()) {
            Box banner{right + 6, top, w - 12, 22};
            ui.fill(banner, 0x482e30);
            auto prefix = diagnostics_.row() < 0 ? "" : "Ln " + std::to_string(diagnostics_.row()+1) + "  ";
            ui.text({right+10, top, w-20, 22}, prefix + issue, 0xffb0a6);
            if (ui.click(banner) && diagnostics_.row() >= 0) {
                search_.close();
                d.move(d.lineStart(diagnostics_.row()));
                reveal_ = true;
            }
            top += 25;
        }
        int rows = std::max(1, (ui.height - 48 - top) / 20), cols = std::max(4, (w - 58) / 9);
        int x = right + 48, y = top;
        pageRows_ = std::max(1, rows - 1);
        int row = d.row(d.cursor), col = d.column(d.cursor);
        if (reveal_) {
            first_ = std::clamp(first_, row - rows + 1, row);
            left_ = std::clamp(left_, col - cols + 1, col);
            reveal_ = false;
        }
        first_ += ui.scroll({right, 40, w, h});
        int lines = d.lineCount();
        first_ = std::clamp(first_, 0, std::max(0, lines - rows));
        Box page{x, y, cols * 9, rows * 20};
        ui.fill({right, y, w, page.h}, 0x202124);
        auto pos = d.lineStart(first_);
        int cx = x + (col - left_) * 9, cy = y + (row - first_) * 20;
        int suggestions = std::min(6, int(d.choices.size()));
        int start = std::max(0, d.choice - suggestions + 1);
        Box menu{std::clamp(cx, x, std::max(x, ui.width - 181)), cy + 20, 179, suggestions * 21};
        if (menu.y + menu.h > y + page.h)
            menu.y = cy - menu.h;
        bool popup = suggestions && row >= first_ && row < first_ + rows;
        if (ui.mouse.pressed && ui.hover(page)) search_.close();
        if (ui.mouse.pressed)
            drag_ = ui.hover(page) && !(popup && ui.hover(menu));
        if (!ui.mouse.down && !ui.mouse.pressed)
            drag_ = false;
        for (int n = first_; n < std::min(lines, first_ + rows); ++n) {
            auto stop = d.end(pos);
            int top = y + (n - first_) * 20;
            if (row == n)
                ui.fill({right, top, w, 20}, 0x292e33);
            if (drag_ && ui.hover({x, top, page.w, 20})) {
                auto at = d.atColumn(pos, left_ + int((ui.mouse.x - x + 4) / 9));
                d.move(at, !ui.mouse.pressed);
                if (ui.mouse.pressed && ui.gestures.twice && at < stop) {
                    auto isWord = [&](std::size_t i) {
                        return CodeDocument::word(d.text[i]) || static_cast<unsigned char>(d.text[i]) >= 128;
                    };
                    if (isWord(at)) {
                        while (d.anchor > pos && isWord(d.prev(d.anchor))) d.anchor = d.prev(d.anchor);
                        while (d.cursor < stop && isWord(d.cursor)) d.cursor = d.next(d.cursor);
                    }
                    drag_ = false;
                }
                popup = false;
            }
            if (ui.click({right,top,46,20})) {
                search_.close();
                d.move(pos);
                d.move(std::min(d.text.size(), stop + 1), true);
                popup = false;
            }
            search_.highlight(ui, d, {x, top, page.w, 20}, pos, stop, left_);
            auto [a, b] = std::minmax(d.cursor, d.anchor);
            if (a != b && a <= stop && b >= pos) {
                int l = std::clamp(d.column(std::max(a, pos)) - left_, 0, cols);
                int r = std::clamp(d.column(std::min(b, stop)) - left_, 0, cols);
                ui.fill({x + l * 9, top, (r - l) * 9, 20}, 0x34577a);
            }
            ui.text({right + 4, top, 40, 20}, std::to_string(n + 1), diagnostics_.row() == n ? 0xff8276 : row == n ? 0xdadada : 0x82898f, true);
            line(ui, {x, top, page.w, 20}, pos);
            if (!search_.active() && row == n && cx >= x && cx < x + page.w)
                ui.fill({cx, top + 1, 1, 18}, 0xffffff);
            pos = stop + 1;
        }
        if (popup) {
            ui.fill(menu, 0x353535);
            for (int i = 0; i < suggestions; ++i) {
                Box b{menu.x, menu.y + 21 * i, menu.w, 21};
                if (d.choice == i + start || ui.hover(b))
                    ui.fill(b, 0x325c87);
                ui.text({b.x + 6, b.y, b.w - 10, b.h}, d.choices[start + i]);
                if (ui.click(b)) {
                    d.choice = start + i;
                    d.accept();
                    reveal_ = true;
                    break;
                }
            }
            ui.outline(menu, 0x636363);
        }
        auto hint = search_.active() ? search_.help() : d.hint();
        ui.text({right + 8, ui.height - 48, w - 12, 23},
                "Ln " + std::to_string(row + 1) + "   Col " + std::to_string(col + 1) + "     " + (hint.empty() ? info : std::string(hint)),
                0xbdbdbd);
    }
};
}
