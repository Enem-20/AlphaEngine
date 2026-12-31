#pragma once
#include "AnimationStudio.hpp"
#include "AnimationMotionChecks.hpp"

namespace Editor {
inline Status checkAnimationStateCreation(Surface& ui) {
    AnimationDocument doc;
    doc.install(AnimationDocument::create(true));
    AnimationGraph graph;
    AnimationControls controls;
    int scroll{};
    auto frame = [&](PointerState pointer={}) {
        ui.begin(nullptr);
        ui.mouse = pointer;
        graph.draw(ui,{40,50,720,260},doc,controls,5,scroll);
    };
    auto drag = [&](float x,float y,float u,float v) {
        frame({.x=x,.y=y,.down=true,.pressed=true,.inside=true});
        frame({.x=u,.y=v,.released=true,.inside=true});
    };
    auto drop = [&](float x) {
        ui.begin(nullptr);
        ui.mouse = {.x=110,.y=125,.pressed=true,.released=true,.inside=true,
                    .pressX=x,.pressY=129,.releaseX=355,.releaseY=185,
                    .hasEdgePositions=true,.pressInside=true,.releaseInside=true};
        graph.draw(ui,{40,50,720,260},doc,controls,5,scroll);
        graph.drawMenu(ui,nullptr,doc,controls,scroll);
        return graph.menuActive() && !graph.linking();
    };
    auto choose = [&](int row) {
        ui.begin(nullptr);
        ui.mouse = {.x=369,.y=197.f+22*row,.pressed=true,.inside=true};
        graph.drawMenu(ui,nullptr,doc,controls,scroll);
    };
    auto linked = [&](Anim::Target from,Anim::Target to) {
        const auto& edges=doc.asset().transitions;
        return !graph.menuActive() && doc.player.target==to && edges.size()==1 &&
               edges[0].from==from && edges[0].to==to && edges[0].input==5 && edges[0].fade==doc.fade;
    };
    doc.fade=.72f;
    if (!drop(200) || doc.dirty()) return fail("Dragging to empty space should open the state menu without editing");
    graph.cancel();
    if (graph.menuActive() || doc.dirty()) return fail("Cancelling the state menu modified the document");
    drag(90,125,110,125);
    drag(54,94,448,169);
    const auto positions=doc.layout.nodes;
    const auto selection=doc.layout.selection;
    const auto original=doc.player.target;
    if (positions[0].x!=50 || selection!=std::vector<int>{0,1}) return fail("Animation selection setup");
    if (!drop(650)) return fail("Could not create from a blend tree");
    choose(0);
    if (!linked({0,true},{2}) || doc.asset().clips.size()!=3)
        return fail("Adding a clip shifted the source of its new transition");
    const auto inserted=doc.layout.nodes;
    if (inserted.size()!=4 || inserted[3]!=positions[2] || doc.layout.selection!=std::vector<int>{2})
        return fail("Inserting a clip moved the blend tree");
    doc.undo(false);
    frame();
    if (doc.layout.nodes!=positions || doc.layout.selection!=selection || doc.player.target!=original ||
        doc.selectedTransition!=-1) return fail("Undo lost animation state placement or selection");
    if (doc.dirty() || doc.asset().clips.size()!=2 || !doc.asset().transitions.empty())
        return fail("The new state and its transition must be one undo operation");
    doc.undo(true);
    frame();
    if (doc.layout.nodes!=inserted || doc.layout.selection!=std::vector<int>{2} ||
        doc.player.target!=Anim::Target{2} || doc.selectedTransition!=0)
        return fail("Redo lost animation state placement or selection");
    if (doc.asset().clips.size()!=3 || doc.asset().transitions.size()!=1) return fail("Connected clip redo");
    doc.undo(false);
    if (!drop(425)) return fail("Could not open the blend tree creation menu");
    choose(1);
    if (!linked({1},{1,true}) || doc.asset().blends.size()!=2 ||
        doc.blend().branches.front().target!=Anim::Target{1}) return fail("New blend tree used the wrong source");
    doc.undo(false);
    auto full=AnimationDocument::create(false);
    while (full.clips.size()<Anim::File::maxClips)
        full.clips.push_back({"Clip "+std::to_string(full.clips.size()),1,true,{}});
    doc.install(std::move(full));
    if (!drop(200)) return fail("A full clip list should still allow a blend tree");
    choose(0);
    if (!linked({0},{0,true})) return fail("Incompatible clip creation was not filtered from the state menu");
    ui.begin(nullptr);
    return {};
}

inline Status checkAnimationGraphGestures(Surface& ui) {
    AnimationDocument doc;
    doc.install(AnimationDocument::create(true));
    AnimationGraph graph;
    AnimationControls controls;
    int scroll{};
    auto frame = [&](PointerState mouse, MouseFrame gestures={}) {
        ui.begin(nullptr);
        ui.mouse = mouse;
        ui.gestures = std::move(gestures);
        graph.draw(ui,{40,50,720,260},doc,controls,2,scroll);
    };
    auto press = [&](float x,float y) { frame({.x=x,.y=y,.down=true,.pressed=true,.inside=true}); };
    auto hold = [&](float x,float y) { frame({.x=x,.y=y,.down=true,.inside=true}); };
    auto release = [&](float x,float y) { frame({.x=x,.y=y,.released=true,.inside=true}); };
    auto drag = [&](float x,float y,float u,float v) {
        press(x,y);
        hold(u,v);
        release(u,v);
    };
    auto edge = [&](Anim::Target from, Anim::Target to) {
        const auto& edges = doc.asset().transitions;
        return edges.size()==1 && edges[0].from==from && edges[0].to==to &&
               edges[0].input==2 && edges[0].fade==doc.fade && edges[0].threshold==.5f;
    };
    drag(200,129,340,129);
    if (!edge({0},{1}) || graph.linking()) return fail("Dragging + did not create one state transition");
    auto first = doc.revision();
    press(270,129);
    hold(550,129);
    if (doc.revision()!=first) return fail("State drag mutated the asset before release");
    graph.cancel();
    release(550,129);
    drag(270,129,100,129); // Self-link.
    drag(230,129,270,129); // Still over the same wire.
    for (float x : {230.f,200.f}) {
        frame({.x=335,.y=210,.pressed=true,.released=true,.inside=true,
               .pressX=x,.pressY=129,.releaseX=270,.releaseY=129,
               .hasEdgePositions=true,.pressInside=true,.releaseInside=true});
        if (doc.revision()!=first || graph.menuActive() || graph.linking())
            return fail("One-frame drag onto a wire treated it as empty space");
    }
    drag(270,129,795,129); // Outside the graph.
    if (doc.revision()!=first || !edge({0},{1})) return fail("Cancelled transition was detached");
    drag(270,129,550,129);
    if (!edge({0},{0,true})) return fail("Transition destination did not follow the pointer");
    doc.undo(false);
    if (doc.revision()!=first || !edge({0},{1})) return fail("Reconnecting must be a single undo step");
    drag(230,129,550,129);
    if (!edge({0,true},{1})) return fail("Transition source did not follow the pointer");
    doc.undo(false);
    drag(270,129,280,207);
    if (!doc.asset().transitions.empty() || graph.menuActive()) return fail("Dropping a transition on the background did not detach it");
    doc.undo(false);
    if (doc.revision()!=first || !edge({0},{1}) || doc.selectedTransition!=0) return fail("Transition detach undo");
    if (!doc.edit("Finished",[](auto& asset){
        asset.clips[0].loop = false;
        asset.transitions[0].trigger = Anim::Trigger::Finished;
    })) return fail("Cannot prepare a finished transition");
    const auto finished = doc.revision();
    auto candidate=doc.asset().transitions[0];
    if (Anim::File::transitionError(doc.asset(),candidate)) return fail("Non-looping source rejected");
    candidate.from={0,true};
    if (!Anim::File::transitionError(doc.asset(),candidate)) return fail("Finished accepted a blend tree source");
    drag(230,129,550,129);
    if (!controls.failed || doc.revision()!=finished || !edge({0},{1}))
        return fail("Invalid finished transition damaged the original");
    doc.undo(false);
    doc.undo(false);
    drag(54,94,448,169); // Frame the two clips, leaving the tree outside.
    press(95,125);
    hold(95,210);
    graph.cancel();
    release(95,210);
    drag(95,125,95,210);
    if (doc.dirty()) return fail("Workspace layout modified the animation asset");
    // Use both moved positions. The release position is distinct from the final pointer sample.
    press(200,214);
    frame({.x=100,.y=260,.released=true,.inside=true,.releaseX=315,.releaseY=214,
           .hasEdgePositions=true,.releaseInside=true});
    if (!edge({0},{1})) return fail("Marquee did not move both selected clips or cancel the first drag");
    doc.undo(false);
    frame({.x=95,.y=260,.inside=true},{.pressed=MiddleButton,.held=MiddleButton});
    frame({.x=145,.y=260,.inside=true},{.held=MiddleButton});
    frame({.x=145,.y=260,.inside=true});
    drag(250,214,600,129);
    if (!edge({0},{0,true})) return fail("Middle pan or isolated tree position is wrong");
    auto full=doc.asset();
    auto transition=full.transitions.front();
    full.transitions.assign(Anim::File::maxTransitions,transition);
    doc.install(std::move(full));
    if (Anim::File::canAddTransition(doc.asset()) || doc.connect(transition) || doc.addTree(transition) || doc.dirty())
        return fail("Transition capacity differs between controls and document commands");
    ui.begin(nullptr);
    return {};
}

inline Status checkAnimationMenus(Surface& ui) {
    if (auto s=checkAnimationStateCreation(ui); !s) return s;
    if (auto s=checkAnimationGraphGestures(ui); !s) return s;
    AnimationDocument doc;
    doc.install(AnimationDocument::create(true));
    AnimationGraph graph;
    AnimationControls controls;
    int scroll{};
    auto pointer = [&](int x, int y, bool right=false) {
        ui.begin(nullptr);
        ui.mouse = {.x=float(x), .y=float(y), .pressed=!right, .inside=true};
        ui.gestures.pressed = right ? RightButton : LeftButton;
    };
    auto diagram = [&](int x, int y, bool right=false) {
        pointer(x,y,right);
        if (graph.menuActive()) graph.drawMenu(ui,nullptr,doc,controls,scroll);
        else graph.draw(ui,{40,50,720,260},doc,controls,0,scroll);
    };
    doc.select({1});
    diagram(90,112,true);
    if (!graph.menuActive() || doc.player.target.index!=0) return fail("State menu selected the wrong clip");
    diagram(102,124);
    diagram(320,120);
    if (doc.asset().transitions.size()!=1 || doc.asset().transitions.front().to.index!=1)
        return fail("State menu did not connect the clicked states");
    diagram(240,129,true);
    diagram(252,129+4*22+12);
    if (!doc.asset().transitions.empty()) return fail("Transition menu did not remove the selected edge");
    doc.undo(false);
    if (doc.asset().transitions.size()!=1) return fail("Transition removal was not undoable");
    AnimationBlendPanel tree;
    doc.select({0,true});
    pointer(300,144,true);
    tree.draw(ui,{12,50,700,190},doc,controls);
    if (!tree.menuActive() || doc.branch!=1) return fail("Blend input menu missed the clicked branch");
    pointer(312,144+3*22+12);
    tree.drawMenu(ui,nullptr,doc,controls);
    if (doc.blend().branches.size()!=1 || doc.blend().branches.front().threshold!=0)
        return fail("Blend input menu removed the wrong branch");
    doc.undo(false);
    AnimationTimeline timeline;
    doc.select({});
    pointer(461,67,true);
    if (!timeline.draw(ui,{12,30,720,150},doc) || !timeline.menuActive() || !doc.key() || doc.player.time!=1)
        return fail("Timeline menu did not target the clicked key");
    pointer(473,67+4*22+12);
    if (!timeline.drawMenu(ui,nullptr,doc) || doc.key()) return fail("Timeline menu failed to remove a key");
    doc.undo(false);
    if (!doc.key()) return fail("Timeline menu removal was not undoable");
    ui.begin(nullptr);
    return {};
}

inline Status checkAnimation(const std::filesystem::path& root) {
    if (auto status = checkAnimationMotion(root/"Motion"); !status) return status;
    using enum Anim::Channel;
    auto close = [](float a,float b){return std::abs(a-b) < .0002f;};
    Anim::Key keys[]{{0,0,Anim::Curve::Step},{1,1,Anim::Curve::Smooth,1}};
    if (Anim::evaluate(keys,.99f) != 0 || Anim::evaluate(keys,1) != 1)
        return fail("Incorrect held animation key");
    keys[0].curve = Anim::Curve::Smooth;
    if (!close(Anim::evaluate(keys,.25f),.15625f)) return fail("Incorrect smooth interpolation");
    keys[0].curve = Anim::Curve::Hermite;
    keys[0].outSlope = 1;
    if (!close(Anim::evaluate(keys,.25f),.25f)) return fail("Incorrect tangent interpolation");

    constexpr Anim::Rig::Bone joints[]{{"Root"},{"Tip",0,{{1,0,0}}}};
    const Anim::Rig::Track tracks[]{{0,Roll,keys}};
    const Anim::Rig::Clip clips[]{{"Rotate",1,true,tracks}};
    const Anim::Rig rig{false,30,joints,clips,{}};
    keys[0].curve = Anim::Curve::Linear;
    keys[1].value = 180;
    Anim::Pose pose[2];
    if (!Anim::sample(rig,{},.5f,pose) || !close(pose[1].world.origin.x,0) || !close(pose[1].world.origin.y,1) ||
        Anim::sample(rig,{},0,std::span(pose).first(1))) return fail("2D animation hierarchy or pose capacity");
    auto matrix = Anim::Matrix::from({{3,4,5},{0,90,0},{2,1,1}});
    Vec3 local{}, vertex{};
    if (!matrix.local({3,4,3},local) || !close(local.x,1) || !close(local.y,0) || !close(local.z,0))
        return fail("3D animation inverse bind");
    Anim::Influence skin[]{{0,1,{1,0,0}},{1,1,{1,0,0}}};
    if (!Anim::skin(pose,skin,vertex) || !close(vertex.x,0) || !close(vertex.y,1.5f))
        return fail("Weighted skin deformation");

    Anim::Asset asset;
    asset.bones.push_back({"Root"});
    asset.clips = {{"Idle",1,true,{{0,X,{{0,0}}},{0,Roll,{{0,350}}}}},
                   {"Walk",2,false,{{0,X,{{0,8}}},{0,Roll,{{0,10}}}}}};
    asset.blends = {{"Speed",1,.5f,{{0,{0}},{1,{1}}}},
                    {"Power",1,.5f,{{0,{0,true}},{1,{1}}}}};
    if (!Anim::sample(asset,{0,true},.25f,pose) || !close(pose[0].local.position.x,4) ||
        !close(pose[0].local.rotation.z,360)) return fail("Angle wrap in blend");
    if (!Anim::sample(asset,{1,true},.25f,pose) || !close(pose[0].world.origin.x,6))
        return fail("Nested blend weights");
    float parameters[]{0,1};
    if (!Anim::sample(asset,{1,true},.25f,pose,parameters) || !close(pose[0].world.origin.x,8))
        return fail("Runtime blend override");
    Anim::Player player;
    if (!player.update(asset,1.5f,pose) || !close(player.time,.5f)) return fail("Animation loop");
    player.play({1},pose,1);
    if (!player.update(asset,.5f,pose) || !close(pose[0].world.origin.x,4) ||
        !player.update(asset,3,pose) || player.playing || !close(pose[0].world.origin.x,8))
        return fail("Crossfade or end of clip");
    asset.blends[0].branches.front().target = {0,true};
    if (Anim::File::encode(asset) || Anim::sample(asset,{0,true},0,pose)) return fail("Cyclic blend tree accepted");
    if (Anim::File::decode("{}")) return fail("Missing animation sections accepted");

    AnimationDocument document;
    document.install(AnimationDocument::create(true,true));
    document.select({1});
    document.bone = 1;
    document.channel = Roll;
    document.seek(.25f);
    if (!document.set(42) || !document.key()) return fail("Cannot insert key");
    auto edited = *document.key();
    edited.time = 0;
    if (document.changeKey(edited) || !document.key()) return fail("Overlapping key accepted");
    edited.time = .5f;
    if (!document.changeKey(edited) || !document.removeKey() || document.key()) return fail("Cannot retime or delete key");
    document.undo(false);
    if (!document.key() || !close(document.key()->value,42)) return fail("Animation undo");
    if (document.removeBone() || document.removeTarget()) return fail("Referenced animation object removed");
    if (!document.addTree() || !document.tree()) return fail("Cannot create nested tree");
    std::error_code ec;
    std::filesystem::create_directories(root,ec);
    if (ec) return fail("Animation test root");
    AnimationStorage store(root);
    if (store.save(document,"../escaped") || !store.save(document,"Sample") || document.dirty())
        return fail("Animation save or unsafe path accepted");
    AnimationDocument restored;
    AnimationStorage reader(root);
    if (!reader.load(store.path(),restored) || restored.asset().blends.size() != 2 ||
        !restored.asset().spatial || restored.asset().bones.size() != 3)
        return fail("Cannot reopen saved animation");
    auto original = Anim::File::encode(document.asset()), saved = Anim::File::encode(restored.asset());
    if (!original || !saved || *original != *saved) return fail("Lost animation data");
    {
        auto donor=AnimationDocument::create(true,true);
        auto rig=donor;
        donor.bones[0].name="actor:Root";
        donor.bones[1].name="actor|Arm";
        donor.bones[2].name="actor/Hand";
        rig.bones[1].name="other:Arm";
        rig.bones.push_back({"other:Hand",1});
        AnimationMapping mapping;
        mapping.targets[0]="";
        if (mapping.match(donor,rig)!=1 || mapping.targets.contains(2) || mapping.targets[1]!="other:Arm")
            return fail("Retarget ambiguity or manual skip lost");
        mapping.targets[2]="other:Hand";
        auto rules=mapping.resolve(rig);
        if (!rules || rules->size()!=3 || rules->front().target!=Anim::BoneMap::skip ||
            rules->back().target!=3) return fail("Explicit bone selection");
        AnimationDocument target;
        target.install(rig);
        target.layout.nodes={{10,10},{20,20},{30,30}};
        if (!target.transfer(donor,1,*rules,true) || target.asset().clips.size()!=4 ||
            target.asset().clips[2].name!="Idle 2" || target.asset().clips[3].name!="Wave 2" ||
            target.asset().clips[2].tracks.size()!=1 || target.asset().clips[3].tracks[1].bone!=3 ||
            target.layout.nodes[4].x!=30 || target.player.target.index!=3)
            return fail("Batch retarget lost mapping, state layout or active clip");
        target.undo(false);
        if (target.asset().clips.size()!=2 || target.layout.nodes[2].x!=30) return fail("Batch undo");
        auto invalid=*rules;
        invalid[2].target=1;
        if (target.transfer(donor,1,invalid,true) || target.asset().clips.size()!=2 ||
            !target.canUndo(true)) return fail("Conflicting batch changed document or history");
        target.undo(true);
        if (target.asset().clips.size()!=4 || !Anim::File::encode(target.asset())) return fail("Batch redo");
        std::swap(rig.bones[2],rig.bones[3]);
        auto moved=mapping.resolve(rig);
        if (!moved || moved->back().target!=2) return fail("Mapping did not follow target name");
        rig.bones[2].name="Palm";
        if (mapping.resolve(rig)) return fail("Dangling bone mapping accepted");
    }
    {
        AnimationDocument target;
        auto data=AnimationDocument::create(true,true);
        data.layers.push_back({2,1,.5f});
        data.bodies.push_back({1});
        data.feet.push_back({2});
        target.install(std::move(data));
        auto donor=store.donor("Sample");
        if (!donor || store.donor("../Sample") || !target.transfer(*donor,0) ||
            target.asset().clips.size()!=3 || target.player.target.index!=2)
            return fail("Animation transfer or donor boundaries");
        target.undo(false);
        if (target.asset().clips.size()!=2) return fail("Retarget undo");
        target.undo(true);
        target.bone=2;
        if (target.asset().clips.size()!=3 || target.removeBone()) return fail("Retarget redo or dangling foot");
        target.play();
        target.update(.016f);
        if (target.physical.size()!=1 || !target.physical.front().started)
            return fail("Animation physical preview");
    }
    if (std::filesystem::exists(root/"src/animations/Sample.hpp") ||
        !writeDocumentFile(store.path(),"{}") || store.save(document,"Sample") ||
        reader.load(store.path(),restored) || restored.asset().blends.size() != 2)
        return fail("Unexpected C++ export, external overwrite or invalid animation load");
    restored.select({0});
    restored.bone = 0;
    restored.channel = X;
    for (int i = 0; i < 90; ++i)
        if (!restored.set(float(i))) return fail("Cannot populate animation history");
    for (int i = 0; i < 90; ++i) restored.undo(false);
    if (!restored.key() || restored.key()->value != 9 || !restored.canUndo(true))
        return fail("Lost oldest reachable pose when trimming animation history");
    restored.undo(true);
    if (!restored.key() || restored.key()->value != 10) return fail("Trimmed animation redo");
    return {};
}
}
