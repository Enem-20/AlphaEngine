#include "Check.hpp"
#include <Alpha/Engine/Authoring/SaveInspector.hpp>
#include <Alpha/Engine/Animation.hpp>
#include <Alpha/Engine/Camera3D.hpp>
#include "../src/tools/server/FrameReference.hpp"
#include "../src/tools/server/ScreenReference.hpp"
#include "../src/tools/server/ProjectOptions.hpp"
#include "../src/tools/editor/vcs/SceneMerge.hpp"
#include "../src/tools/editor/project/DataSheet.hpp"

using namespace Alpha;
using namespace Alpha::Engine;

namespace {
struct OldSave {
    static constexpr auto type = "Player1";
    int coins{};
};
struct NewSave {
    static constexpr auto type = "Player2";
    using Previous = OldSave;
    int coins{};
    std::string title;
    static NewSave upgrade(const Previous& value) noexcept { return {value.coins, "new"}; }
    static Status validateSave(const NewSave& next) {
        if (next.coins<0) return fail("Invalid coins");
        return {};
    }
};
void saveChecks() {
    using Inspector = Authoring::SaveInspector<NewSave>;
    auto bytes=serialize(OldSave{72});
    CHECK(bytes);
    auto doc=Inspector::edit(*bytes);
    CHECK(doc && doc->contains("coins") && doc->contains("new"));
    CHECK(!Inspector::edit(*bytes,R"({"coins":-1,"title":"bad"})"));
    CHECK(!Inspector::edit(*bytes,R"({"coins":"eight","title":"corrupt"})"));
    auto edited=Inspector::edit(*bytes,R"({"coins":8,"title":"saved"})");
    CHECK(edited && !deserialize<OldSave>(*edited));
    const auto path=std::filesystem::current_path()/"project-checks.migrated.asav";
    CHECK(createSaveFile(path,*edited));
    CHECK(!createSaveFile(path,*bytes));
    auto loaded=loadVersionedSave<NewSave>(path);
    CHECK(loaded && loaded->coins==8 && loaded->title=="saved");
    CHECK(std::filesystem::remove(path));
    bytes->pop_back();
    CHECK(!Inspector::edit(*bytes));
}
}
static void validation() {
    auto parse = [](std::vector<std::string> values) {
        Server::ProjectOptions options;
        Net::SceneCredentials keys;
        std::vector<char*> arguments;
        for (auto& s : values) arguments.push_back(s.data());
        return options.parse(int(arguments.size()), arguments.data(), keys);
    };
    CHECK(parse({"server", "check", "--project", ".", "--module", __FILE__}));
    CHECK(parse({"server","check","--project",".","--module",__FILE__,"--check-screen","a.bmp","--pixels-tolerance","2"}));
    CHECK(!parse({"server","check","--project",".","--module",__FILE__,"--screenshot","a.bmp","--check-screen","b.bmp"}));
    CHECK(!parse({"server","check","--project",".","--module",__FILE__,"--check-screen","a.bmp","--pixels-tolerance","256"}));
    using Shot = Server::ScreenReference;
    std::uint8_t pixels[]{12,34,56,0,255,128,0,255};
    auto image = Shot::bitmap(pixels,1,2);
    CHECK(image.size()==62 && image[54]==0 && image[58]==56);
    CHECK(Shot::compare(image,image,0));
    pixels[0]+=3;
    auto altered = Shot::bitmap(pixels,1,2);
    CHECK(!Shot::compare(image,altered,2) && Shot::compare(image,altered,3));
    CHECK(!Shot::compare(image,Shot::bitmap(pixels,2,1),255));
    CHECK(!parse({"server", "check", "--project", ".", "--module", __FILE__, "--players", "3"}));
    CHECK(!parse({"server", "check", "--project", ".", "--module", __FILE__, "--frames", "36001"}));
    CHECK(!parse({"server", "check", "--project", ".", "--module", __FILE__, "--replay", "a", "--record", "a"}));
    CHECK(!parse({"server", "local", "--project", ".", "--module", __FILE__, "--reference", "a"}));
    CHECK(parse({"server", "check", "--project", ".", "--module", __FILE__, "--seed", "0"}));
    CHECK(parse({"server", "check", "--project", ".", "--module", __FILE__, "--seed", "4294967295"}));
    CHECK(!parse({"server", "check", "--project", ".", "--module", __FILE__, "--seed", "4294967296"}));
    CHECK(!parse({"server", "check", "--project", ".", "--module", __FILE__, "--seed", "1", "--seed", "0"}));
    CHECK(!parse({"server", "local", "--project", ".", "--module", __FILE__, "--seed", "1"}));
}
static void scenes() {
    using Editor::Vcs::SceneMerge;
    SceneMerge merge;
    constexpr auto base = R"({"objects":[{"id":1,"name":"A","components":[{"type":"HP","fields":[{"name":"hp","value":5}]}]},{"id":2,"parent":1}]})";
    constexpr auto local = R"({"objects":[{"id":2,"parent":1},{"id":1,"name":"B","components":[{"type":"HP","fields":[{"name":"hp","value":6}]}]}]})";
    constexpr auto other = R"({"objects":[{"id":1,"name":"A","components":[{"type":"HP","fields":[{"name":"hp","value":9}]}]},{"id":2,"parent":1,"x":50}]})";
    CHECK(merge.load(local,other,base));
    CHECK(merge.changes.size() == 1 && merge.changes[0].path == R"(/objects[1]/components["HP"]/fields["hp"]/value)");
    CHECK(!merge.resolve());
    merge.changes[0].choice = SceneMerge::Choice::Incoming;
    auto text = merge.resolve();
    CHECK(text);
    auto json = Alpha::Json::Codec{}.parse(*text);
    CHECK(json);
    auto& objects = *json->find("objects")->getIf<Alpha::Json::Array>();
    CHECK(objects.size() == 2 && *objects[0].find("x") == Alpha::Json::Value{50});
    CHECK(*objects[1].find("name") == Alpha::Json::Value{"B"} && text->contains(R"("value":9)"));
    CHECK(merge.load(base,local) && merge.changes.size() == 3);
    CHECK(!merge.load(base, "{}"));
    auto cyclic = R"({"objects":[{"id":1,"parent":2},{"id":2,"parent":1}]})";
    CHECK(merge.load(cyclic,cyclic) && !merge.resolve());
}
static void cinematicChecks() {
    constexpr SequenceKey keys[]{{0,0,200,1},{0,10,300,0},{1,0,90,0},{2,2,8,2},{3,1,12,2},{4,0,50,0}};
    constexpr SequenceTrack bindings[]{{0,Cue::CameraX,1},{1,Cue::FieldOfView,1},
        {2,Cue::Event,5},{3,Cue::Event,4},{4,Cue::AudioGain,0}};
    static_assert(Cinematic(keys,bindings).valid());
    Transform transform;
    Camera3D camera;
    struct Audio { bool playing; unsigned trigger; float volume,pitch; } audio{};
    Cinematic clip(keys,bindings);
    std::vector<int> events;
    auto apply=[&](SequenceSample s) {
        if (s.transform(transform) || s.camera(camera) || s.audio(audio)) return;
        events.push_back(s.value);
    };
    clip.advance(0,6,apply);
    CHECK(transform.position.x==2.5f && camera.verticalFov==90 && audio.volume==.5f);
    clip.seek(10,apply);
    CHECK(transform.position.x==3 && events.size()==2 && events[0]==12 && events[1]==8);
    struct Clips { std::array<int,1> clips{}; } rig;
    Animation::Player player;
    std::span<Animation::Pose> pose;
    SequenceSample sample{{3,Cue::AnimationTime,4},0,90};
    CHECK(sample.animation(player,rig,pose) && player.time==1.5f);
    using Sheet = Editor::DataSheet;
    Sheet sheet;
    CHECK(sheet.read(R"([{"track":0,"tick":0,"value":0,"mode":0}])",Sheet::Kind::Sequence));
    CHECK(sheet.addTrack(Cue::FieldOfView,8) && sheet.addTrack(Cue::AudioTrigger,2));
    CHECK(sheet.place(1,10,true) && !sheet.place(1,10,true) && sheet.place(2,5,false));
    auto bytes=sheet.encode();
    CHECK(bytes && sheet.read(*bytes,Sheet::Kind::Sequence));
    CHECK(sheet.tracks.size()==3 && sheet.tracks[1].target==8 && sheet.keys[2].tick==5);
    CHECK(sheet.rom().contains("static_assert(cinematic.valid())"));
    CHECK(!sheet.bindTrack(3,Cue::CameraX,1) && sheet.bindTrack(0,Cue::CameraY,3));
    CHECK(sheet.tracks[0].target==3 && sheet.tracks[0].channel==Cue::CameraY);
    CHECK(sheet.changeRow(sheet.cells.size()-1,true) && sheet.tracks.size()==2);
    CHECK(!sheet.read(R"({"keys":[{"track":0,"tick":0,"value":0,"mode":0}],"bindings":[{"track":0,"channel":12,"target":0}]})",Sheet::Kind::Sequence));
}
static void sheets() {
    constexpr SequenceKey frames[]{{0,10,-32768,1},{0,30,32767,0},{1,5,100,2},{1,7,200,2}};
    static_assert(Sequence(frames).valid());
    static_assert(Sequence(frames).sample(0,20)==-1);
    static_assert(Sequence(frames).sample(0,31)==32767);
    static_assert(Sequence(frames).sample(1,7,88)==88);
    static_assert(Sequence(frames).sample(0,3,7)==7);
    int calls = 0;
    Sequence(frames).events(1,5,7,[&](auto k){ CHECK(k.value==100); ++calls; });
    CHECK(calls==1);
    using Kind = Editor::DataSheet::Kind;
    Editor::DataSheet table;
    CHECK(!table.read(R"([{"HP":80},{"HP":"bad"}])",Kind::Table));
    CHECK(table.read(R"([{"HP":80},{"HP":90}])",Kind::Table));
    CHECK(table.edit(0,"125") && !table.edit(0,"false"));
    CHECK(table.changeRow(0,false) && table.cells.size()==3);
    CHECK(table.changeRow(2,true) && table.cells.size()==2);
    CHECK(table.cells[1].text()=="125");
    CHECK(table.read(R"({"nodes":[{"id":"n","sentences":["Hello"],"options":[{"id":"o","text":"Yes"}]}]})",Kind::Dialogue));
    CHECK(table.cells.size()==2 && table.cells[0].label=="nodes[n].options[o].text");
    CHECK(table.edit(0,"Да") && table.encode()->contains("Да"));
    CHECK(table.read(R"({"x":{"hp":40},"points":[1,2,3]})",Kind::Save));
    CHECK(table.cells.size()==4 && table.edit(0,"30"));
    CHECK(table.read(R"([{"track":1,"tick":0,"value":65,"mode":1},{"track":1,"tick":60,"value":5,"mode":0}])",Kind::Sequence));
    CHECK(table.rom().contains("{1,60,5,0}"));
    CHECK(!table.changeRow(0,false));
    CHECK(!table.encode());
    CHECK(table.edit(5,"30") && table.refresh() && table.encode());
    CHECK(!table.read(R"([{"track":1,"tick":65536,"value":0,"mode":0}])",Kind::Sequence));
}
int main() {
    sheets();
    scenes();
    validation();
    saveChecks();
    cinematicChecks();
    auto path = std::filesystem::current_path() / "test-render-inputs.avf";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::uint8_t pixels[]{1,2,3,4};
    Material material;
    DrawCommand command{};
    command.surface.material = &material;
    RenderFrame frame{};
    frame.commands = &command;
    frame.count = 1;
    frame.atlas = {nullptr, 1, 1, 1, pixels};
    Server::FrameReference writer;
    CHECK(writer.begin(path, true, "Test", 1, 1));
    CHECK(writer.inspect(frame, 1));
    CHECK(writer.finish(path));
    CHECK(!writer.finish(path));
    auto matches = [&] {
        Server::FrameReference reader;
        return reader.begin(path, false, "Test", 1, 1) && reader.inspect(frame, 1) && reader.finish(path);
    };
    ++frame.atlas.revision;
    CHECK(matches());
    Server::FrameReference wrong;
    CHECK(!wrong.begin(path, false, "Test", 2, 1));
    ++pixels[2]; CHECK(!matches()); --pixels[2];
    command.points[2].x = 34; CHECK(!matches()); command.points[2].x = 0;
    material.a = .75f; CHECK(!matches()); material.a = 1;
    CHECK(matches());
    CHECK(writeDocumentFile(path, "truncated"));
    CHECK(!matches());
    std::filesystem::remove(path, ec);
}
