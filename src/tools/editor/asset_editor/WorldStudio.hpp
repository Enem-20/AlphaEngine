#pragma once
#include "EditorProject.hpp"
#include <Alpha/Engine/Authoring/TerrainScene.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include "Project.hpp"
#include "WorldMap.hpp"

namespace Editor {
class WorldStudio {
    StudioDocument<World::Draft> doc_;
    World::Hashes hashes_;
    World::Map map_;
    Authoring::WorldSource source_;
    Authoring::WorldFiles files_;
    Authoring::WorldDependencies assets_;
    Result<Authoring::WorldBake> bake_;
    std::vector<Vec3> path_;
    std::string issue_;
    int route_{}, object_{-1}, point_{-1}, scroll_{}, panelHeight_{};
    bool dragging_{}, moved_{};
    bool memory_{};
    std::optional<World::NavigationTool> navigation_;
    void navigation(bool active) {
        if (active == navigation_.has_value()) return;
        dragging_ = false;
        scroll_ = 0;
        if (active) {
            map_.objects = memory_ = false;
            map_.mesh = true;
            map_.highlightedRegion.reset();
            navigation_.emplace();
            if (bake_) navigation_->scan(bake_->grid);
        } else navigation_.reset();
        if (bake_) map_.cache(bake_->grid,navigation_ ? &*navigation_ : nullptr);
    }
    Alpha::Engine::WorldLimits desktop_{}, ps1_{};
    Authoring::WorldBudget pcBudget_{}, discBudget_{};
    Authoring::WorldRoute& route() { return doc_.value.routes[route_]; }
    void limits() {
        desktop_ = Alpha::Engine::desktopWorldLimits;
        ps1_ = Alpha::Engine::ps1WorldLimits;
        auto data = Editor::project.files().read(doc_.root / "limits.json");
        if (!data) return;
        auto json = Alpha::Json::Codec{}.parse(*data);
        if (!json) return;
        auto value = [](const Alpha::Json::Value* section, Alpha::Engine::WorldLimits& limits) {
            if (!section) return;
            auto read = [&](const char* key, unsigned& out) {
                if (auto* entry = section->find(key))
                    if (auto n = entry->getIf<std::int64_t>(); n && *n > 0 && *n <= 0xffffffffu) out = unsigned(*n);
            };
            read("streamBytes", limits.streamBytes);
            read("worldStateBytes", limits.worldStateBytes);
            read("worldSlots", limits.worldSlots);
            read("worldReads", limits.worldReads);
        };
        value(&*json, desktop_);
        value(&*json, ps1_);
        value(json->find("desktop"), desktop_);
        value(json->find("ps1"), ps1_);
    }
    void trace() {
        path_.clear();
        issue_.clear();
        if (!bake_) {
            issue_ = bake_.error();
            return;
        }
        auto found = Authoring::WorldRouter::find(bake_->grid, route());
        if (!found) {
            issue_ = found.error();
            return;
        }
        path_ = Authoring::WorldRouter::corners(bake_->grid, *found, doc_.value.flat);
    }
    void rebuild() {
        dragging_ = false;
        map_.highlightedRegion.reset();
        point_ = -1;
        route_ = std::min(route_, int(doc_.value.routes.size()) - 1);
        bake_ = Authoring::WorldBuilder::bake(source_, doc_.value.settings);
        if (bake_) {
            const auto maximum = doc_.value.settings.budget;
            pcBudget_ = bake_->forecast(std::min(maximum, desktop_.streamBytes), false, desktop_.worldSlots);
            discBudget_ = bake_->forecast(std::min(maximum, ps1_.streamBytes), true, ps1_.worldSlots);
            assets_ = files_.partition(*bake_);
            if (navigation_) navigation_->scan(bake_->grid);
            map_.cache(bake_->grid,navigation_ ? &*navigation_ : nullptr);
        }
        trace();
    }
    void interact(Surface& ui) {
        if (!bake_) return;
        map_.input(ui, bake_->grid);
        if (navigation_) {
            auto& tool = *navigation_;
            tool.hover.reset();
            if (ui.mouse.inside) {
                tool.hover = map_.cell(bake_->grid,map_.cursor(ui));
                if (ui.mouse.pressed && tool.click(bake_->grid,doc_)) rebuild();
            }
            if (bake_) map_.draw(ui,doc_.value,source_,*bake_,tool.path(),route_,-1,-1,&tool);
            return;
        }
        if (memory_) {
            if (ui.mouse.inside) map_.highlightedRegion = map_.regionAt(ui, *bake_);
            map_.draw(ui, doc_.value, source_, *bake_, path_, route_, object_, point_);
            return;
        }
        map_.highlightedRegion.reset();
        if (!(ui.gestures.held & LeftButton)) dragging_ = false;
        if (ui.mouse.inside) {
            if (map_.objects) {
                if (ui.mouse.pressed) object_ = map_.pick(ui, source_);
            } else {
                auto cursor = map_.cursor(ui);
                auto& points = route().points;
                if (ui.mouse.pressed) {
                    point_ = map_.pick(ui, route(), bake_->grid);
                    dragging_ = point_ >= 0;
                    moved_ = false;
                }
                if ((ui.mouse.pressed || dragging_) && std::abs(cursor.x) <= 1.e7f && std::abs(cursor.z) <= 1.e7f) {
                    auto& g = bake_->grid;
                    auto cell = map_.cell(g, cursor);
                    if (g.walkable(cell)) {
                        auto p = g.center(cell);
                        if (!doc_.value.flat) p.y = g.heights[g.index(cell)];
                        if (dragging_ && points[point_] != p) {
                            if (!moved_) doc_.checkpoint();
                            moved_ = true;
                            points[point_] = p;
                            trace();
                        } else if (!dragging_ && points.size() < 128) {
                            doc_.checkpoint();
                            point_ = int(points.size());
                            points.push_back(p);
                            trace();
                        }
                    } else if (ui.mouse.pressed && !dragging_)
                        doc_.error("Choose a walkable cell");
                }
            }
        }
        map_.draw(ui, doc_.value, source_, *bake_, path_, route_, object_, point_);
    }
    void layers(Surface& ui, int& y) {
        if (bake_ && bake_->grid.maxLayers > 1) {
            auto& grid = bake_->grid;
            auto layer = map_.layer;
            if (ui.button({10, y, 30, 24}, "<", false, layer > 0)) --layer;
            ui.text({46, y, 220, 24}, layer ? "Below top by " + std::to_string(layer) : "Top surface");
            if (ui.button({276, y, 30, 24}, ">", false, layer + 1 < grid.maxLayers)) ++layer;
            if (layer != map_.layer) {
                point_ = -1;
                dragging_ = false;
                map_.layer = layer;
                map_.cache(grid,navigation_ ? &*navigation_ : nullptr);
            }
            y += 28;
        }
    }
    void routes(Surface& ui, Window* window, int& y) {
        layers(ui,y);
        auto& routes = doc_.value.routes;
        auto change = [&](int i) {
            route_ = i;
            point_ = -1;
            dragging_ = false;
            trace();
        };
        if (ui.button({10, y, 30, 24}, "<", false, route_ > 0)) change(route_ - 1);
        ui.text({45, y, 132, 24}, "Route " + std::to_string(route_ + 1) + " / " + std::to_string(routes.size()));
        if (ui.button({174, y, 30, 24}, ">", false, route_ + 1 < int(routes.size()))) change(route_ + 1);
        if (ui.button({210, y, 44, 24}, "New", false, routes.size() < 32)) {
            doc_.checkpoint();
            routes.emplace_back();
            change(int(routes.size()) - 1);
        }
        if (ui.button({258, y, 48, 24}, "Drop", false, routes.size() > 1)) {
            doc_.checkpoint();
            routes.erase(routes.begin() + route_);
            change(std::max(0, route_ - 1));
        }
        y += 30;
        if (ui.button({10, y, 72, 24}, "Loop", route().closed)) {
            doc_.checkpoint();
            route().closed = !route().closed;
            trace();
        }
        if ((ui.button({88, y, 131, 24}, "Delete point", false, point_ >= 0) ||
             (window && window->isKeyPressed(Key::Delete))) &&
            point_ >= 0) {
            doc_.checkpoint();
            route().points.erase(route().points.begin() + point_);
            change(route_);
        }
        if (ui.button({224, y, 82, 24}, "Clear", false, !route().points.empty())) {
            doc_.checkpoint();
            route().points.clear();
            change(route_);
        }
        y += 29;
        ui.text({10, y, 295, 22},
                std::to_string(route().points.size()) + " stops    " + std::to_string(path_.size()) + " path vertices",
                Palette::secondary);
        y += 28;
    }
    void objects(Surface& ui, int& y) {
        using namespace Authoring;
        auto& items = source_.objects;
        if (items.empty()) {
            ui.text({10, y, 295, 22}, "No objects in this plane");
            y += 28;
            return;
        }
        if (ui.button({10, y, 30, 24}, "<", false, object_ > 0)) --object_;
        if (ui.button({276, y, 30, 24}, ">", false, object_ + 1 < int(items.size()))) ++object_;
        ui.text({46, y, 224, 24}, object_ >= 0 ? items[object_].name : "Pick an object", Palette::heading);
        y += 30;
        if (object_ < 0) return;
        auto& item = items[object_];
        auto& rules = doc_.value.settings.rules;
        auto it = rules.find(item.id);
        auto rule = it != rules.end() ? it->second : WorldRule{};
        bool changed = false;
        static constexpr const char* roles[]{"Auto", "Floor", "Wall", "Ignore"};
        static constexpr const char* states[]{"Auto", "Always", "Stream"};
        for (int i = 0; i < 4; ++i)
            if (ui.button({10 + 75 * i, y, 71, 24}, roles[i], int(rule.role) == i)) {
                rule.role = WalkRole(i);
                changed = true;
            }
        y += 30;
        for (int i = 0; i < 3; ++i)
            if (ui.button({10 + 100 * i, y, 96, 24}, states[i], int(rule.residency) == i, i != 2 || !item.persistent)) {
                rule.residency = Residency(i);
                changed = true;
            }
        if (changed) {
            doc_.checkpoint();
            if (rule == WorldRule{})
                rules.erase(item.id);
            else
                rules[item.id] = rule;
            rebuild();
        }
        y += 28;
        if (bake_) {
            const bool managed = std::ranges::any_of(
                bake_->regions, [&](auto& r) { return std::ranges::binary_search(r.objects, item.id); });
            ui.text({10, y, 296, 22},
                    std::string(roles[int(rule.role == WalkRole::Auto ? item.role : rule.role)]) +
                        (managed ? " / streamed" : " / stays loaded") +
                        (item.scripted ? " / Lua" : ""),
                    Palette::secondary);
        }
        y += 28;
    }
    void panel(Surface& ui, Window* window, bool compact) {
        auto& draft = doc_.value;
        auto& s = draft.settings;
        int y = 8;
        ui.text({10, y, compact ? 190 : 296, 22}, draft.scene + (draft.flat ? "   /   XY" : "   /   XZ"), Palette::heading);
        if (compact && ui.button({206,y,100,22},"Navigation",bool(navigation_))) navigation(!navigation_);
        y += 30;
        if (navigation_) {
            layers(ui,y);
            const auto edit = navigation_->panel(ui,y,doc_,bake_ ? &bake_->grid : nullptr);
            if (edit == World::NavigationTool::Edit::Route) {
                route_ = int(doc_.value.routes.size())-1;
                point_ = -1;
                navigation(false);
                trace();
            } else if (edit == World::NavigationTool::Edit::Rebuild) rebuild();
        } else if (memory_) {
            ui.text({10, y, 296, 22}, "Region estimate  /  bytes", Palette::heading);
            y += 26;
            if (bake_ && map_.highlightedRegion && *map_.highlightedRegion < bake_->regions.size()) {
                auto id = *map_.highlightedRegion;
                const auto& r = bake_->regions[id];
                const auto& a = assets_.costs[id];
                auto row = [&](std::string_view label, std::uint64_t pc, std::uint64_t ps1) {
                    ui.text({10,y,93,22}, label);
                    ui.text({106,y,98,22}, std::to_string(pc));
                    ui.text({208,y,98,22}, std::to_string(ps1));
                    y += 24;
                };
                ui.text({10,y,296,22}, "#" + std::to_string(id) + "    " + std::to_string(r.objects.size()) +
                    " objects    " + std::to_string(assets_.regions[id].size()) + " assets");
                y += 25;
                ui.text({106,y,98,22}, "PC", Palette::heading);
                ui.text({208,y,98,22}, "PS1", Palette::heading);
                y += 24;
                row("Chunk",r.upperBytes(false),r.upperBytes(true));
                row("Assets",a.ram,a.psRam);
                row("VRAM",a.vram,a.psVram);
                ui.text({10,y,296,22}, "Excludes index and ECS state", Palette::muted);
            } else ui.text({10,y,296,22}, "Hover over a region on the map");
            y += 29;
        } else if (map_.objects)
            objects(ui, y);
        else
            routes(ui, window, y);
        ui.text({10, y, 296, 22}, "Navigation", Palette::heading);
        y += 27;
        auto field = [&](std::string_view title, float number, auto set) {
            ui.text({10, y, 141, 24}, title);
            ui.text({157, y, 80, 24}, World::Output::number(number), Palette::secondary);
            int d = int(ui.button({274, y, 32, 24}, "+")) - int(ui.button({238, y, 32, 24}, "-"));
            if (d) {
                doc_.checkpoint();
                set(d);
                rebuild();
            }
            y += 28;
        };
        field("Cell", s.pitch, [&](int d) { s.pitch = std::clamp(s.pitch * (d > 0 ? 2.f : .5f), .01f, 10000.f); });
        auto step = [&](std::string_view title, float& f, float delta, float min = 0, float max = 10000) {
            field(title, f, [&](int d) { f = std::clamp(f + delta * d, min, max); });
        };
        step("Agent radius", s.radius, s.pitch * .25f);
        if (!draft.flat) {
            step("Agent height", s.height, .1f, .01f);
            step("Step height", s.step, .05f);
            step("Slope (deg)", s.slope, 5, 0, 85);
        }
        y += 8;
        ui.text({10, y, 296, 22}, "Streaming", Palette::heading);
        y += 27;
        field("Chunk (cells)", s.side, [&](int d) { s.side = std::clamp(d > 0 ? s.side * 2 : s.side / 2, 2u, 256u); });
        step("Load margin", s.margin, s.pitch, 0, 100000);
        field("Budget (KiB)", s.budget / 1024.f,
              [&](int d) { s.budget = std::clamp(d > 0 ? s.budget * 2 : s.budget / 2, 256u, 1u << 30); });
        panelHeight_ = y + 8;
        if (!bake_) return;
        ui.text({10, y, 296, 24},
                std::to_string(bake_->regions.size()) + " chunks    " + std::to_string(bake_->managed) + " objects");
        y += 26;
        ui.text({10, y, 296, 24}, std::to_string(2 * bake_->walkable) + " nav triangles");
        y += 34;
        ui.text({10, y, 296, 22}, "Stream peak / budget (bytes)", Palette::heading);
        y += 24;
        ui.text({10, y, 296, 22}, "PC slots " + std::to_string(desktop_.worldSlots) +
                "   reads " + std::to_string(desktop_.worldReads) + "   PS1 slots " +
                std::to_string(ps1_.worldSlots), Palette::muted);
        y += 24;
        auto forecast = [&](std::string title, const Authoring::WorldBudget& f) {
            auto color = f.fitsPeak() ? Palette::success : f.fitsOne() ? Palette::warning : Palette::error;
            ui.text({10, y, 296, 24}, title + "    " + std::to_string(f.peak) + " / " + std::to_string(f.budget),
                    color);
            y += 24;
            if (!f.fitsPeak()) {
                ui.text({10, y, 296, 24}, f.fitsOne() ? "May evict nearby chunks" : "Largest chunk exceeds budget",
                        color);
                y += 24;
            }
        };
        forecast("PC", pcBudget_);
        forecast("PS1", discBudget_);
        ui.text({10, y, 296, 24}, "Index + 4 slots. PS1 incl. CD padding", Palette::muted);
        y += 32;
        ui.text({10, y, 296, 24}, "Streamed assets (" + std::to_string(assets_.assets.size()) + ")", Palette::heading);
        y += 24;
        auto budget = [&](std::string_view name, unsigned& value, unsigned maximum) {
            field(name, value / 1024.f,
                  [&](int d) { value = std::clamp(d > 0 ? value * 2 : value / 2, 1024u, maximum); });
        };
        auto largest = [&](std::uint64_t ram, std::uint64_t video, unsigned r, unsigned v) {
            auto kib = [](std::uint64_t n) { return std::to_string((n + 1023) / 1024); };
            ui.text({10, y, 296, 24}, "Largest (est.)  " + kib(ram) + " / " + kib(video) + " KiB",
                    ram > r || video > v ? Palette::warning : Palette::muted);
            y += 26;
        };
        auto stateCap = [&](unsigned amount, unsigned cap) {
            const auto size = cap % 1024 ? std::to_string(cap) + " B" : std::to_string(cap / 1024) + " KiB";
            ui.text({10, y, 296, 24}, "All scenes  " + size,
                    amount > cap ? Palette::warning : Palette::muted);
            y += 26;
        };
        budget("PC RAM (KiB)", s.ram, 1u << 30);
        budget("PC VRAM (KiB)", s.vram, 1u << 30);
        budget("PC state (KiB)", s.state, 1u << 30);
        stateCap(s.state, desktop_.worldStateBytes);
        largest(assets_.largestRam, assets_.largestVram, s.ram, s.vram);
        budget("PS1 RAM (KiB)", s.psRam, 2u << 20);
        budget("PS1 VRAM (KiB)", s.psVram, 1u << 20);
        budget("PS1 state (KiB)", s.psState, 2u << 20);
        stateCap(s.psState, ps1_.worldStateBytes);
        largest(assets_.largestPsRam, assets_.largestPsVram, s.psRam, s.psVram);
        field("Asset ops/frame", s.assetOperations,
              [&](int d) { s.assetOperations = unsigned(std::clamp(int(s.assetOperations) + d, 1, 64)); });
        field("Asset time (us)", s.assetMicros,
              [&](int d) { s.assetMicros = unsigned(std::clamp(int(s.assetMicros) + 100 * d, 0, 1000000)); });
        if (assets_.external)
            ui.text({10, y, 296, 24}, std::to_string(assets_.external) + " external assets", Palette::warning);
        panelHeight_ = y + (assets_.external ? 32 : 8);
    }

  public:
    Status open(const std::filesystem::path& root, std::filesystem::path path, const Document& doc,
                StudioFiles* files = nullptr) {
        doc_.files = files;
        const auto& scenes = doc.edit.data.scenes;
        if (path.empty()) {
            if (unsigned(doc.edit.page) >= scenes.size()) return fail("Select a scene first");
            auto linked = World::Output::linked(root, scenes[doc.edit.page].name);
            if (!linked) return fail(linked.error());
            path = *linked;
            if (files && !path.empty())
                if (auto status = files->check(path); !status) return status;
        }
        if (auto s = doc_.open(root, path, "assets/worlds", "World", ".world.json",
                               [&](auto text) { return World::Draft::parse(text, hashes_); });
            !s)
            return s;
        auto& draft = doc_.value;
        if (path.empty()) {
            auto& scene = scenes[doc.edit.page];
            draft.scene = scene.name;
            draft.flat = std::ranges::none_of(scene.objects, [](const auto& object) { return object.spatial(); });
            if (draft.flat) draft.settings = Authoring::WorldSettings::canvas();
        }
        auto scene = std::ranges::find(scenes, draft.scene, &Scene::name);
        if (scene == scenes.end()) return fail("World scene is missing. Restore its name or update the world source");
        source_ = Authoring::WorldScene::capture(*scene, draft.flat);
        if (auto s = Authoring::TerrainScene::prepare(source_, *scene, root / "assets"); !s) return s;
        if (auto s = files_.inspect(root / "assets", *scene); !s) return s;
        limits();
        rebuild();
        return {};
    }
    bool active() const { return doc_.active(); }
    auto editPath() const { return doc_.editPath(); }
    bool dirty() const { return doc_.dirty(); }
    Status save() {
        if (!bake_) return fail(bake_.error());
        if (!pcBudget_.fitsOne()) return fail("Increase Budget or use smaller chunks");
        return World::Output::save(doc_, *bake_, hashes_, assets_);
    }
    void draw(Surface& ui, Window* window, float) {
        if (!doc_.chrome(ui, window, "World Editor", [&] { return save(); }, [&] { rebuild(); })) return;
        const int w = ui.width - 322;
        Box area{6, 84, w - 12, ui.height - 148}, side{w, 48, 318, ui.height - 83};
        if (ui.button({8, 51, 60, 26}, "Fit")) map_.fit();
        if (ui.button({74, 51, 78, 26}, "Routes", !navigation_ && !memory_ && !map_.objects)) {
            navigation(false);
            memory_ = map_.objects = false;
            scroll_ = 0;
        }
        if (ui.button({158, 51, 82, 26}, "Objects", !memory_ && map_.objects)) {
            navigation(false);
            memory_ = false;
            scroll_ = 0;
            map_.objects = true;
            dragging_ = false;
        }
        if (ui.button({252, 51, 75, 26}, "Mesh", map_.mesh)) map_.mesh = !map_.mesh;
        if (ui.button({332, 51, 90, 26}, "Borders", map_.borders)) map_.borders = !map_.borders;
        if (ui.button({428, 51, 86, 26}, "Memory", memory_)) {
            navigation(false);
            memory_ = !memory_;
            if (memory_) map_.borders = true;
            scroll_ = 0;
            dragging_ = false;
        }
        if (w >= 622 && ui.button({520,51,96,26},"Navigation",bool(navigation_))) navigation(!navigation_);
        ui.fill(area, Palette::inset);
        ui.region(area, 0, 0, area.w, area.h, [&] { interact(ui); });
        ui.fill(side, Palette::panel);
        scroll_ = std::clamp(scroll_ + ui.scroll(side) * 42, 0, std::max(0, panelHeight_ - side.h));
        ui.region(side, 0, scroll_, side.w, side.h, [&] { panel(ui, window, w < 622); });
        if (navigation_ && bake_) {
            ui.text({8,ui.height-61,w-10,24}, navigation_->hint(),
                    navigation_->warning() ? Palette::warning : Palette::secondary);
            return;
        }
        ui.text({8, ui.height - 61, w - 10, 24},
                issue_.empty() ? (memory_ ? "Hover over a region to inspect memory    Wheel zoom    Middle pan"
                                          : map_.objects ? "Click object    Wheel zoom    Middle pan"
                                               : "Click to add / drag stops    Del remove    Wheel zoom    Middle pan")
                               : issue_,
                issue_.empty() ? Palette::secondary : Palette::error);
    }
};
} // namespace Editor
