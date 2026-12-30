#include "ShaderStudio.hpp"
#include "ShaderCanvas.hpp"
#include "ShaderSession.hpp"
#include "ShaderPreview.hpp"
#include "ShaderGpuPreview.hpp"
#include "EditorProject.hpp"
#include <charconv>
#include <deque>

namespace Editor {
using Shaders::Document;
using Shaders::Graph;
using Shaders::Op;
using Shaders::spec;
using Shaders::Storage;

struct ShaderStudio::State {
    explicit State(Storage files) : storage(std::move(files)) {}
    Storage storage;
    enum class Mode { Editor, Library, Reference, Close, Activate, Rename, Number, Texture, Formula, Label };
    Mode mode{};
    Document doc;
    Graph saved;
    Shaders::Canvas canvas;
    std::shared_ptr<Shaders::Preview> preview = std::make_shared<Shaders::Preview>();
    Shaders::GpuPreview gpu;
    Shaders::Session session;
    bool useGpu{true}, compact{};
    int map{-1};
    std::deque<Graph> past, future;
    bool changed{}, rebuild{true}, effects{true}, plane{}, open{true}, sliding{};
    int scroll{}, libraryScroll{}, inspectorScroll{}, left{}, slider{-1}, page{};
    std::string message, warning, filename, prompt, order;
    std::vector<std::string> library;
    CodeDocument input;
    float* field{};
    float minimum{}, maximum{};
    Box sliderBox{};

    bool typing() const {
        return mode == Mode::Rename || mode == Mode::Number || mode == Mode::Texture ||
               mode == Mode::Formula || mode == Mode::Label;
    }
    bool dirty() const { return changed || filename != doc.name; }
    void remember() {
        if (past.size() >= 64) past.pop_front();
        past.push_back(doc.graph);
        future.clear();
        changed = true;
    }
    void edited() {
        changed = !(doc.graph == saved);
        rebuild = true;
    }
    void edit(auto change) {
        Graph old = doc.graph;
        change();
        if (old == doc.graph) return;
        if (past.size() >= 64) past.pop_front();
        past.push_back(std::move(old));
        future.clear();
        edited();
    }
    void undo(bool redo) {
        auto& from = redo ? future : past;
        auto& to = redo ? past : future;
        if (from.empty()) return;
        to.push_back(std::move(doc.graph));
        doc.graph = std::move(from.back());
        from.pop_back();
        canvas.clearSelection();
        slider = -1;
        message.clear();
        edited();
    }
    void load(Document file) {
        doc = std::move(file);
        session.reset();
        compact = false;
        filename = doc.name;
        if (filename.empty()) {
            auto names = storage.list();
            filename = "Surface";
            for (unsigned i = 2; std::ranges::contains(names, filename); ++i) filename = "Surface" + std::to_string(i);
            doc.name = filename;
        }
        saved = doc.graph;
        plane = bool(doc.graph.first(Op::Shadow));
        canvas.reset(false);
        if (auto n = doc.graph.first(Op::PBR)) canvas.selected = n->id;
        else if (auto n = doc.graph.first(Op::Custom)) canvas.selected = n->id;
        past.clear();
        future.clear();
        mode = Mode::Editor;
        changed = false;
        rebuild = true;
        effects = true;
        message.clear();
        warning.clear();
        scroll = inspectorScroll = page = 0;
        slider = -1;
    }
    void save(bool draft = false) {
        auto s = storage.save(doc, filename, draft);
        if (!s) {
            message = s.error();
            return;
        }
        saved = doc.graph;
        changed = false;
        session.reset();
        rebuild = true;
        message = draft ? "Graph draft saved. Outputs unchanged."
                        : "Generated shaders/" + filename + ".slang, materials/" + filename + ".mat and graphics/" +
                              filename + ".json";
    }
    void close() {
        if (dirty())
            mode = Mode::Close;
        else
            open = false;
    }
    void text(Mode next, std::string title, std::string value) {
        input.move(0);
        input.move(input.text.size(), true);
        input.replace(std::move(value));
        input.move(0);
        input.move(input.text.size(), true);
        mode = next;
        if (mode==Mode::Formula) rebuild=true;
        prompt = std::move(title);
        left = 0;
        message.clear();
    }
    static std::string format(float value) {
        char buf[32];
        auto r = std::to_chars(buf, buf + sizeof(buf), value, std::chars_format::general, 6);
        return std::string(buf, r.ptr);
    }
    void accept() {
        if (mode == Mode::Rename) {
            if (!Document::validName(input.text)) {
                message = "Use 1-48 letters, digits, _ or -.";
                return;
            }
            filename = input.text;
        } else if (mode==Mode::Formula || mode==Mode::Label) {
            auto* node=doc.graph.get(canvas.selected);
            if (!node) return;
            if (mode==Mode::Formula) {
                if (auto s=Shaders::Session::syntax(input.text); !s) { message=s.error(); return; }
                edit([&]{node->expression=input.text;});
            } else {
                if (input.text.size()>48 || input.text.find_first_of("\r\n")!=std::string::npos) {
                    message="Enter up to 48 bytes on one line";
                    return;
                }
                edit([&]{node->label=input.text;});
            }
        } else if (mode == Mode::Texture) {
            if (!MaterialRules::relativePath(input.text)) {
                message = "Use a path under assets, e.g. textures/oak.png";
                return;
            }
            edit([&] { (map < 0 ? doc.graph.texture : doc.graph.maps[map]) = input.text; });
        } else if (mode == Mode::Number) {
            float v{};
            auto end = input.text.data() + input.text.size();
            auto result = std::from_chars(input.text.data(), end, v);
            if (result.ec != std::errc{} || result.ptr != end || !(v >= minimum && v <= maximum)) {
                message = "Range " + format(minimum) + " to " + format(maximum);
                return;
            }
            edit([&] { *field = v; });
        }
        mode = Mode::Editor;
        message.clear();
    }
    void keys(const std::vector<TextInput::Input>& events, Window* window) {
        for (const auto& event : events) {
            auto key = event.key.scancode;
            bool ctrl = hasModifier(event.key.mod, KeyModifier::Control);
            if (key == Key::Escape) {
                if (mode==Mode::Formula) rebuild=true;
                if (mode != Mode::Editor)
                    mode = Mode::Editor;
                else if (!canvas.cancel())
                    close();
                return;
            }
            if (typing()) {
                if (key == Key::Enter) {
                    accept();
                    return;
                }
                if (!event.text.empty())
                    TextInput::insert(input, event.text, true);
                else
                    (void)TextInput::edit(input, event.key, window, true);
                if (mode==Mode::Formula) {
                    rebuild=true;
                    message.clear();
                }
                continue;
            }
            if (mode != Mode::Editor || event.key.repeat) continue;
            if (ctrl && key == Key::S) save();
            if (ctrl && key == Key::Z) undo(hasModifier(event.key.mod, KeyModifier::Shift));
            if (ctrl && key == Key::Y) undo(true);
            if (key == Key::Delete && canvas.selected) remove();
        }
    }
    void remove() {
        edit([&] { canvas.removeSelection(doc.graph); });
        slider = -1;
    }
    void choose(bool reference=false) {
        library = storage.list();
        if (reference) std::erase(library,filename);
        mode = reference ? Mode::Reference : Mode::Library;
        message.clear();
        libraryScroll = 0;
    }
    void dialog(Surface& ui,GameFrame& frame,Runtime* runtime) {
        const bool choosing=mode==Mode::Library || mode==Mode::Reference;
        const int w = std::min(540, ui.width - 16);
        const int h = std::min(choosing || mode==Mode::Formula ? 400 : 176, ui.height - 16);
        int x = (ui.width - w) / 2, y = (ui.height - h) / 2;
        ui.fill({0, 0, ui.width, ui.height}, Palette::inset);
        ui.fill({x, y, w, h}, Palette::panel);
        ui.outline({x, y, w, h}, Palette::focus);
        ui.text({x + 14, y + 6, w - 28, 26},
                mode == Mode::Library    ? "Open Shader Graph"
                : mode == Mode::Reference ? "Use a saved graph as a node"
                : mode == Mode::Close    ? "Unsaved graph"
                : mode == Mode::Activate ? "Apply Render Graph"
                                         : prompt,
                Palette::heading);
        if (ui.button({x + w - 96, y + h - 39, 82, 25}, "Cancel")) {
            if (mode==Mode::Formula) rebuild=true;
            mode = Mode::Editor;
            return;
        }
        if (choosing) {
            Box b{x + 12, y + 38, w - 24, h - 100};
            const char* templates[]{"New    PBR + bloom", "New    Unlit", "New    Shadow receiver",
                                     "New    Reusable node with inputs A and B"};
            int presets=mode==Mode::Reference ? 0 : int(std::size(templates));
            int total = int(library.size()) + presets;
            if (!total) ui.text({b.x,b.y,b.w,26},"First create a reusable node with New, then save it.",Palette::secondary);
            int count = std::max(1, b.h / 26);
            libraryScroll = std::clamp(libraryScroll + ui.scroll(b), 0, std::max(0, total - count));
            for (int i = libraryScroll; i < std::min(total, libraryScroll + count); ++i) {
                auto title = i < presets ? std::string(templates[i]) : library[i - presets] + std::string(Document::extension);
                if (!ui.button({b.x, b.y + (i - libraryScroll) * 26, b.w, 24}, title)) continue;
                if (mode==Mode::Reference) {
                    auto* node=doc.graph.get(canvas.selected);
                    if (!node || node->op!=Op::Subgraph) return;
                    edit([&] { node->reference=library[i]; });
                    mode=Mode::Editor;
                } else if (i < presets) {
                    Document file;
                    file.graph = i == 3 ? Graph::function() : i == 2 ? Graph::shadows() : Graph::preset(i == 0);
                    load(std::move(file));
                } else {
                    auto file = storage.open(storage.source(library[i-presets]));
                    if (file)
                        load(std::move(*file));
                    else
                        message = file.error();
                }
                return;
            }
        } else if (mode == Mode::Close) {
            ui.text({x + 14, y + 44, w - 28, 23}, "Save changes to " + filename + " before closing?");
            if (ui.button({x + 14, y + h - 39, 96, 25}, "Save", true)) {
                save();
                if (!dirty()) open = false;
            }
            if (ui.button({x + 118, y + h - 39, 96, 25}, "Discard")) open = false;
        } else if (mode == Mode::Activate) {
            ui.text({x + 14, y + 40, w - 28, 22}, "Replace assets/graphics.json with graphics/" + filename + ".json?");
            ui.text({x + 14, y + 66, w - 28, 22}, "Keep the previous profile in graphics/before-<hash>.json.",
                    Palette::secondary);
            if (ui.button({x + 14, y + h - 39, 100, 25}, "Apply", true)) {
                auto s = storage.save(doc, filename);
                if (s) s = storage.activate(doc);
                message = s ? "Default graphics profile updated. Reload the game." : s.error();
                mode = Mode::Editor;
            }
        } else {
            TextInput::field(ui, {x + 14, y + 49, w - 28, 28}, input, left, true, {});
            if (mode==Mode::Formula) {
                update(runtime);
                const int size=std::max(0,std::min(h-161,w/2-22));
                if (size>0) picture(ui,frame,{x+14,y+88,size,size});
                constexpr std::string_view help[]{
                    "A, B     wired inputs","P         four sliders","uv, normal, tint, pi",
                    ".x .y .z .w or .r .g .b .a","+   -   *   /   ( )","abs  sqrt  sin  cos  frac",
                    "min  max  pow  dot","saturate  invert  clamp","lerp(A, B, P.x)"};
                for (int i=0;i<int(std::size(help)) && y+110+24*i<=y+h-69;++i)
                    ui.text({x+w/2+6,y+86+24*i,w/2-14,22},help[i],Palette::secondary);
            }
            if (ui.button({x + 14, y + h - 39, 100, 25}, "Set", true)) accept();
        }
        ui.text({x + 14, y + h - 67, w - 28, 23}, mode==Mode::Formula && message.empty() ? warning : message, Palette::warning);
    }
    void update(Runtime* runtime) {
        if (!rebuild && !session.changed(storage) &&
            !(runtime && useGpu && (gpu.available() || !gpu.failure().empty()) && gpu.invalidated(*runtime))) return;
        Graph temporary;
        if (mode==Mode::Formula) {
            temporary=doc.graph;
            if (auto* n=temporary.get(canvas.selected)) n->expression=input.text;
        }
        auto graph=session.material(storage,mode==Mode::Formula ? temporary : doc.graph,filename,compact);
        if (!graph) {
            warning=graph.error();
            order.clear();
            gpu.reset();
            rebuild=false;
            return;
        }
        if (runtime && useGpu) gpu.update(*runtime, *graph, plane, effects && !compact);
        else gpu.reset();
        if (preview.use_count() > 1) {
            auto next = std::make_shared<Shaders::Preview>();
            next->revision = preview->revision;
            preview = std::move(next);
        }
        auto result = gpu.available() ? Status{} : preview->update(*graph, plane, effects && !compact);
        warning = result ? "" : result.error();
        auto sorted = doc.graph.order(doc.graph.first(Op::Screen)->id);
        order = "Pass order";
        if (sorted) {
            for (int id : *sorted) {
                auto* node = doc.graph.get(id);
                order += "  " + std::to_string(id) + " " + std::string(spec(node->op).name);
            }
        } else
            order += "  " + sorted.error();
        if (compact) order="PS1 preview    Base texture and baked color only";
        rebuild = false;
    }
    void picture(Surface& ui, GameFrame& frame, Box area) {
        if (gpu.available()) {
            if (auto s = gpu.draw(frame, area); !s) message = s.error();
            return;
        }
        if (!warning.empty() || preview->rgba.empty()) {
            ui.fill(area, Palette::inset);
            ui.text({area.x, area.y + area.h / 2 - 12, area.w, 24}, "Check graph connections", Palette::warning, true);
            return;
        }
        auto s = frame.batch([&]() -> Status {
            constexpr auto size = Shaders::Preview::size;
            auto page = frame.bind({nullptr, size, size, preview->revision, preview->rgba.data()});
            if (!page) return fail(page.error());
            frame.retain(preview);
            short l = short(area.x), t = short(area.y), r = short(l + area.w), b = short(t + area.h);
            DrawCommand q{{{l, t}, {r, t}, {r, b}, {l, b}}, 0xffffff, 0, 0, size, size, {.page = *page}};
            if (!frame.submit(q)) return fail("Shader preview exceeds the frame budget");
            return {};
        });
        if (!s) message = s.error();
    }
    void control(Surface& ui, Box box, int id, std::string_view label, float& value, float lo, float hi) {
        ui.text({box.x, box.y, box.w - 80, 22}, label);
        if (ui.button({box.x + box.w - 79, box.y, 79, 21}, format(value))) {
            field = &value;
            minimum = lo;
            maximum = hi;
            text(Mode::Number, std::string(label) + "  [" + format(lo) + ", " + format(hi) + "]", format(value));
        }
        Box track{box.x, box.y + 24, box.w, 11};
        if (ui.click(track)) {
            sliding = false;
            slider = id;
            sliderBox = track;
        }
        if (slider == id && (ui.mouse.down || ui.mouse.pressed)) {
            float t = std::clamp((ui.mouse.x - sliderBox.x) / sliderBox.w, 0.f, 1.f);
            float next = std::lerp(lo, hi, t);
            if (next != value) {
                if (!sliding) {
                    remember();
                    sliding = true;
                }
                value = next;
                edited();
            }
        }
        int x = int(std::clamp((value - lo) / (hi - lo), 0.f, 1.f) * (track.w - 6));
        ui.fill({track.x, track.y + 4, track.w, 3}, Palette::border);
        ui.fill({track.x, track.y + 4, x, 3}, Palette::accent);
        ui.fill({track.x + x, track.y, 6, track.h}, Palette::focus);
    }
    void inspector(Surface& ui, GameFrame& frame, Box region) {
        int x = region.x + 9, w = region.w - 18, y = region.y;
        int size = std::clamp(region.h / 3, 80, w);
        int px = x + (w - size) / 2;
        ui.fill({region.x, y, region.w, 31}, Palette::panel);
        if (ui.button({x, y + 4, w / 2 - 2, 23}, plane ? "Plane" : "Sphere")) {
            plane = !plane;
            rebuild = true;
        }
        if (ui.button({x + w / 2 + 2, y + 4, w / 2 - 2, 23}, "Post FX", effects && !compact, !compact)) {
            effects = !effects;
            rebuild = true;
        }
        y += 31;
        ui.fill({region.x, y, px - region.x, size}, Palette::panel);
        ui.fill({px + size, y, region.x + region.w - px - size, size}, Palette::panel);
        picture(ui, frame, {px, y, size, size});
        y += size;
        ui.fill({region.x, y, region.w, region.y + region.h - y}, Palette::panel);
        if (ui.button({x, y, w-61, 22}, gpu.available() ? "GPU preview" : useGpu ? "CPU fallback" : "CPU preview", gpu.available())) {
            useGpu = !useGpu;
            rebuild = true;
        }
        if (ui.button({x+w-57,y,57,22},"PS1",compact)) {
            compact=!compact;
            rebuild=true;
        }
        if (!gpu.failure().empty() && ui.hover({x,y,w,22})) message = gpu.failure();
        y += 25;
        constexpr const char* pages[]{"Node", "Object", "Eye"};
        for (int i = 0; i < 3; ++i)
            if (ui.button({x + i * (w / 3), y, w / 3 - 2, 23}, pages[i], page == i)) {
                page = i;
                inspectorScroll = 0;
            }
        y += 30;
        Box area{x, y, w, region.y + region.h - y - 4};
        auto* node = doc.graph.get(canvas.selected);
        int content = page == 1 ? 262 : page == 2 ? 154 : node && node->op == Op::PBR ? 352 :
                      node && node->op==Op::Custom ? 320 : 252;
        inspectorScroll = std::clamp(inspectorScroll + ui.scroll(area) * 23, 0, std::max(0, content - area.h));
        ui.region(area, 0, inspectorScroll, area.w, area.h, [&] {
            if (page) {
                ui.text({0, 0, w, 23}, page == 1 ? "Preview transform" : "Preview camera",
                        Palette::heading);
                constexpr const char* props[]{"Offset X", "Offset Y", "Offset Z", "Scale X", "Scale Y", "Scale Z"};
                for (int i = 0; i < (page == 1 ? 6 : 3); ++i) {
                    auto& values = page == 2 ? doc.graph.eye : i < 3 ? doc.graph.origin : doc.graph.scale;
                    control(ui, {0, 24 + i * 39, w, 38}, 100 + page * 10 + i,
                            page == 2 ? std::string_view(props[i]).substr(7) : props[i], values[i % 3],
                            i < 3 ? -30.f : .01f, 30.f);
                }
                return;
            }
            if (!node) {
                ui.text({0, 0, w, 24}, "Select a node to edit it.", Palette::secondary);
                ui.text({0, 28, w, 24}, "Drag empty space to pan.", Palette::muted);
                ui.text({0, 54, w, 24}, "Click an output, then an input.", Palette::muted);
                ui.text({0, 80, w, 24}, "Click a wired input to detach.", Palette::muted);
                return;
            }
            auto& op = spec(node->op);
            ui.text({0,0,w-70,22},std::string(op.name)+" "+std::to_string(node->id),Palette::heading);
            if (ui.button({w-68,0,68,22},"Label")) text(Mode::Label,"Node caption (blank for default)",node->label);
            int top = 26;
            if (node->op==Op::Custom) {
                if (ui.button({0,top,w,24},"Edit expression"))
                    text(Mode::Formula,"Custom expression",node->expression);
                ui.text({0,top+25,w,23},node->expression,Palette::secondary);
                top+=54;
            }
            if (node->op==Op::Subgraph) {
                if (ui.button({0,top,w,24},node->reference.empty() ? "Choose graph..." : node->reference))
                    choose(true);
                ui.text({0,top+30,w,22},"Unwired inputs use defaults.",Palette::secondary);
                top+=56;
            }
            for (int i = 0; i < 4; ++i)
                if (!op.labels[i].empty()) {
                    control(ui, {0, top, w, 38}, node->id * 4 + i, op.labels[i], node->values[i], op.low[i],
                            op.high[i]);
                    top += 40;
                }
            if (!op.labels[0].empty() && !canvas.passes) {
                ui.text({0, top, w, 21}, "Uniform  param" + std::to_string(node->id), Palette::secondary);
                top += 24;
            }
            if (node->op == Op::Shadow) {
                ui.text({0, top, w, 22}, "Automatic shadow map", Palette::secondary);
                top += 24;
            }
            if (node->op == Op::PBR) {
                for (unsigned i = 0; i < Graph::MapCount; ++i) {
                    const auto& path = doc.graph.maps[i];
                    const std::string title(Graph::mapNames[i]);
                    if (ui.button({0,top,w,24}, path.empty() ? title + " map..." : title + "  " + std::filesystem::path(path).filename().string())) {
                        map = int(i);
                        text(Mode::Texture, title + " map under assets (blank to remove)", path);
                    }
                    top += 26;
                }
            }
            if (node->op == Op::Texture) {
                map = -1;
                if (ui.button({0, top, w, 24}, doc.graph.texture.empty() ? "Set albedo texture" : doc.graph.texture))
                    text(Mode::Texture, "Texture relative to assets", doc.graph.texture);
                top += 26;
                ui.text({0, top, w, 22}, gpu.available() ? "GPU samples built assets." : "CPU uses a checker.", Palette::muted);
                top += 24;
            }
            if (ui.button({0, top + 3, w, 24}, canvas.multiple() ? "Remove selection" : "Remove node",
                          false, canvas.multiple() || !Shaders::terminal(node->op))) remove();
        });
    }
    void palette(Surface& ui, Box area, Box board) {
        ui.fill(area, Palette::panel);
        int x = area.x + 6, w = area.w - 12;
        ui.text({x, area.y + 1, w, 24}, canvas.passes ? "Add pass" : "Add node", Palette::heading);
        int top = area.y + 28;
        const auto groups = Shaders::nodeGroups(canvas.passes);
        const auto choices = [&](auto visit) {
            if (canvas.wire) Shaders::WireNode::choices(doc.graph, {canvas.wire}, visit);
            else for (auto group : groups) group.each([&](Op op) { visit(Shaders::WireNode{op,-1}); });
        };
        int count = 0;
        choices([&](auto) { ++count; });
        int rows = std::max(1, (area.h - 63) / 26);
        scroll = std::clamp(scroll + ui.scroll(area), 0, std::max(0, count - rows));
        int index = 0;
        std::optional<Shaders::WireNode> picked;
        choices([&](Shaders::WireNode choice) {
            const int line = index++ - scroll;
            if (line < 0 || line >= rows) return;
            std::string label;
            std::string_view title = spec(choice.op).name;
            if (auto input = choice.inputName(); !input.empty()) {
                label.append(title).append(" / ").append(input);
                title = label;
            }
            if (ui.button({x, top, w, 23}, title, false, canvas.canAdd(doc.graph, choice.op)))
                picked = choice;
            top += 26;
        });
        if (picked) {
            canvas.insert(doc.graph, picked->op, board, [&](auto fn) { edit(fn); }, picked->port);
            page = 0;
            if (picked->op==Op::Subgraph) choose(true);
        } else if (!count && canvas.wire)
            ui.text({x,top,w,24}, "No compatible nodes", Palette::muted);
        if (ui.button({x, area.y + area.h - 31, w, 24}, "Go to output")) {
            auto* n = doc.graph.first(canvas.passes ? Op::Screen : Op::Material);
            if (n) canvas.focus(*n, board);
        }
    }
    void draw(Surface& ui, GameFrame& frame, Runtime* runtime) {
        if (mode != Mode::Editor) {
            dialog(ui,frame,runtime);
            return;
        }
        if (!ui.mouse.down) slider = -1;
        int w = ui.width, h = ui.height;
        if (w < 640 || h < 370) {
            ui.fill({0, 0, w, h}, Palette::background);
            ui.text({8, 12, w - 16, 24}, "Resize the window to edit shaders", Palette::heading, true);
            if (ui.button({8, 48, 90, 26}, "Close")) close();
            return;
        }
        int side = std::clamp(w / 5, 214, 292), leftWidth = w < 900 ? 115 : 141;
        Box board{leftWidth, 68, w - side - leftWidth, h - 123};
        ui.fill({0, 0, w, 68}, Palette::background);
        ui.text({10, 4, 119, 26}, "Shader Studio", Palette::heading);
        if (ui.button({131, 5, w - 510, 24}, filename + (dirty() ? " *" : "")))
            text(Mode::Rename, "Graph name in assets/shaders", filename);
        int r = w - 374;
        if (ui.button({r, 5, 68, 24}, "Open", false, !dirty())) choose();
        if (ui.button({r + 72, 5, 67, 24}, "Draft")) save(true);
        if (ui.button({r + 143, 5, 66, 24}, "Save", true)) save();
        if (ui.button({r + 213, 5, 83, 24}, "Apply FX", false, !dirty() && !doc.original.empty()))
            mode = Mode::Activate;
        if (ui.button({r + 301, 5, 66, 24}, "Close")) close();
        if (ui.button({7, 36, 122, 25}, "Shader Graph", !canvas.passes)) {
            canvas.reset(false);
            scroll = page = 0;
        }
        if (ui.button({134, 36, 118, 25}, "Render Graph", canvas.passes)) {
            canvas.reset(true);
            scroll = page = 0;
        }
        if (ui.button({262, 36, 60, 25}, "Undo", false, !past.empty())) undo(false);
        if (ui.button({327, 36, 60, 25}, "Redo", false, !future.empty())) undo(true);
        if (ui.button({393, 36, 67, 25}, "Reset view")) canvas.resetView();
        if (ui.button({466, 36, 74, 25}, "New", false, !dirty())) choose();
        if (ui.button({545,36,74,25}, "HDR", doc.graph.hdr))
            edit([&] { doc.graph.hdr = !doc.graph.hdr; });
        if (w > 690) ui.text({628, 36, 57, 25}, std::to_string(canvas.percent()) + "%", Palette::secondary);
        if (w > 885) ui.text({686, 36, w - 694, 25}, "RMB menu    Wheel zoom    MMB pan    Output → input", Palette::muted);
        palette(ui, {0, 68, leftWidth, board.h}, board);
        int selected = canvas.selected;
        canvas.draw(ui, board, doc.graph, message, [&](auto fn) { edit(fn); }, [&] { remember(); });
        if (selected != canvas.selected) {
            page = inspectorScroll = 0;
            slider = -1;
        }
        update(runtime);
        inspector(ui, frame, {w - side, 68, side, board.h});
        ui.fill({0, h - 55, w, 55}, Palette::background);
        ui.text({10, h - 54, w - 20, 26}, order, Palette::secondary);
        bool issue = !warning.empty();
        std::string tip =
            canvas.connecting()
                ? "Drop on a port to connect. Drop a new wire on the canvas to add a node, or an existing wire to detach."
                : "LMB select   /   Drag a port or wire to connect   /   MMB pan   /   Wheel zoom";
        ui.text({10, h - 29, w - 20, 25},
                issue             ? warning
                : message.empty() ? tip
                                  : message,
                issue ? Palette::warning : Palette::text);
    }
};

ShaderStudio::ShaderStudio() = default;
ShaderStudio::~ShaderStudio() = default;
Status ShaderStudio::open(const std::filesystem::path& file) {
    if (dirty()) return fail("Save or discard the current Shader Graph first");
    Storage storage(project.root, files_);
    Document doc;
    if (file.empty())
        doc.graph = Graph::preset();
    else {
        auto loaded = file.extension()==".mat" ? storage.fromMaterial(file) : storage.open(file);
        if (!loaded) return fail(loaded.error());
        doc = std::move(*loaded);
    }
    state_ = std::make_unique<State>(std::move(storage));
    state_->load(std::move(doc));
    if (file.extension()==".mat" && state_->doc.original.empty()) {
        state_->changed=true;
        state_->message="New graph from material color and texture. Save creates a separate material.";
    }
    return {};
}
bool ShaderStudio::active() const {
    return state_ && state_->open;
}
std::filesystem::path ShaderStudio::editPath() const {
    if (!active() || state_->doc.original.empty()) return {};
    return state_->storage.source(state_->doc.name);
}
void ShaderStudio::previewControls(Surface& ui, int x) {
    auto& s = *state_;
    const bool shader = ui.button({x,5,84,25},"Shader",!s.canvas.passes);
    if (ui.button({x+88,5,88,25},"Render",s.canvas.passes) || shader) {
        s.canvas.reset(!shader);
        s.scroll = s.page = s.inspectorScroll = 0;
    }
}
bool ShaderStudio::dirty() const {
    return active() && state_->dirty();
}
bool ShaderStudio::typing() const {
    return active() && state_->typing();
}
void ShaderStudio::draw(Surface& ui, const std::vector<TextInput::Input>& events, Window* window, float,
                        GameFrame& frame, Runtime* runtime) {
    if (!active()) return;
    auto& s = *state_;
    auto& canvas = s.canvas;
    if (!canvas.menu.active()) s.keys(events, window);
    if (!active()) return;
    auto choice = canvas.menu.overlay(ui, window, [&](Window*) { s.draw(ui, frame, runtime); });
    using Action = Shaders::Canvas::Action;
    if (choice.action == Action::None) return;
    if (choice.action == Action::Delete) s.remove();
    else if (choice.action == Action::Label) {
        if (auto* node = s.doc.graph.get(canvas.selected))
            s.text(State::Mode::Label, "Node caption (blank for default)", node->label);
    } else {
        int selected = canvas.selected;
        canvas.apply(choice, s.doc.graph, [&](auto fn) { s.edit(fn); });
        if (selected != canvas.selected) {
            s.page = s.inspectorScroll = 0;
            if (choice.action == Action::Insert || choice.action == Action::InsertLinked) {
                s.message.clear();
                if (auto* node = s.doc.graph.get(canvas.selected); node && node->op == Op::Subgraph)
                    s.choose(true);
            }
        }
    }
}
}
