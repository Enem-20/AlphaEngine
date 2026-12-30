#pragma once
#include <Alpha/Engine/AnimationActor.hpp>
#include <Alpha/Engine/Authoring/AnimationImport.hpp>
#include <Alpha/Engine/Authoring/CharacterLodBake.hpp>
#include <Alpha/Engine/Authoring/CharacterLodFields.hpp>
#include <Alpha/Engine/Authoring/CharacterImpostor.hpp>
#include <map>
#include <memory>

namespace Alpha::Engine::Authoring {
// Resolve authoring files on the first use of a rig, including negative lookups.
// No game process, generated code or compiled shader is needed to preview a character.
class AnimationPreview {
    struct Resource {
        AnimationSource source;
        std::unique_ptr<AnimationSource> reduced;
        std::shared_ptr<CharacterImpostor> atlas;
        bool attempted{};
        std::string error;
        bool used{};

        bool buildAtlas(const std::filesystem::path& root) {
            if (attempted) return bool(atlas);
            attempted=true;
            std::map<unsigned,std::string> textures;
            if (std::ranges::any_of(source.parts,[](auto& part){return part.image!=~0u;})) {
                auto full=AnimationImport::rebind(root,source.asset,true);
                if (!full) return false;
                textures=std::move(full->textures);
            }
            auto decode=[&](unsigned id,std::size_t limit) {
                auto it=textures.find(id);
                return it!=textures.end() ? decodeImage(it->second,limit).value_or(DecodedImage{}) : DecodedImage{};
            };
            auto image=CharacterImpostor::bake(source.asset,source.parts,64,decode);
            if (image.rgba.empty()) return false;
            atlas=std::make_shared<CharacterImpostor>(std::move(image));
            return true;
        }
        const AnimationSource& model(CharacterLod::Level level) {
            if (level == CharacterLod::Level::Full) return source;
            if (!reduced) reduced = std::make_unique<AnimationSource>(
                CharacterLodBake::reduce(source.asset,source.parts));
            return reduced->parts.empty() ? source : *reduced;
        }
    };
    struct Actor {
        unsigned object{}, group{};
        Animation::Playback clock;
        std::vector<Animation::Pose> pose;
        Resource* resource{};
        const AnimationSource* model{};
        CharacterLod lod;
        CharacterLod::Level level{};
        float coverage{},transition{};
        bool spriteNext{};
        bool drawn{};
    };
    std::map<std::string,Resource,std::less<>> assets_;
    std::vector<Actor> actors_;
    std::vector<Animation::Matrix> palette_;
    std::uint64_t revision_{};
    std::string error_;
    static Status load(const std::filesystem::path& root,std::string_view name,Resource& resource) {
        if (name.empty() || name.size()>96 ||
            name.find_first_of("/\\:\r\n") != name.npos)
            return fail("Set Animator.rig to an animation name (without .anim.json)");
        std::error_code ec;
        auto path = root/"assets"/"animations";
        if (std::filesystem::is_symlink(root/"assets",ec) || std::filesystem::is_symlink(path,ec))
            return fail("Expected a local animation folder");
        auto file=path/(std::u8string(name.begin(),name.end())+u8".anim.json");
        if (!std::filesystem::exists(file,ec) && !ec) {
            for (auto folder : {"animation-sources/","imports/","imports/models/","assets/models/"})
                for (auto ext : {".glb",".gltf",".fbx"}) {
                    auto key=folder+std::string(name)+ext;
                    if (!std::filesystem::is_regular_file(root/std::u8string(key.begin(),key.end()),ec)) continue;
                    auto source=AnimationImport::model(root,key,30);
                    if (!source) return fail(source.error());
                    resource.source=std::move(*source);
                    return {};
                }
            return fail("Set Animator.rig to a model or animation name without extension");
        }
        auto bytes = AnimationSource::bytes(file,16*1024*1024);
        if (!bytes) return fail(bytes.error());
        auto asset = Animation::File::decode(*bytes);
        if (!asset) return fail(asset.error());
        auto source = AnimationImport::rebind(root,*asset);
        if (!source) return fail(source.error());
        source->asset = std::move(*asset);
        resource.source = std::move(*source);
        return {};
    }
    static unsigned index(double v) { return v>=0 && v<=4294967295.0 ? unsigned(v) : ~0u; }
    CharacterLod policy(const auto& components) {
        for (const auto& c : components)
            if (c.type=="Ragdoll3D") return {.enabled=false};
        for (const auto& c : components) {
            if (c.type!="CharacterLod") continue;
            if (auto lod=characterLodFields(c.fields)) return *lod;
            error_=characterLodHint;
            break;
        }
        return {.enabled=false};
    }
    static Animator animator(const auto& fields) {
        Animator a;
        for (auto& f : fields) {
            if (f.name=="rig" && f.text && f.text->size()<sizeof(a.rig)) f.text->copy(a.rig,f.text->size());
            else if (f.name=="group") a.group=index(f.value);
            else if (f.name=="clip") a.clip=index(f.value);
            else if (f.name=="tree") a.tree=f.value!=0;
            else if (f.name=="playing") a.playing=f.value!=0;
            else if (f.name=="speed") a.speed=float(f.value);
            else if (f.name=="input0") a.input0=float(f.value);
            else if (f.name=="input1") a.input1=float(f.value);
            else if (f.name=="input2") a.input2=float(f.value);
            else if (f.name=="input3") a.input3=float(f.value);
        }
        return a;
    }

public:
    struct Mesh {
        unsigned object{};
        unsigned animator{}, bones{};
        CharacterLod::Level level{};
        bool showLod{};
        float coverage{},transition{};
        unsigned angle{},revision{};
        std::shared_ptr<const CharacterImpostor> atlas;
        std::string material;
        std::vector<ModelVertex> vertices;
        std::span<const std::uint32_t> indices;

        Status bindAtlas(auto& frame,auto& renderer) const {
            if (!atlas) return fail("No character atlas");
            auto page=frame.bind({nullptr,atlas->width,atlas->height,revision,atlas->rgba.data()});
            if (!page) return fail(page.error());
            frame.retain(atlas);
            renderer.setSurface({.page=*page},{0,0,static_cast<unsigned short>(atlas->width),
                static_cast<unsigned short>(atlas->height)},0xffffff);
            return {};
        }
    };
    std::vector<Mesh> meshes;
    const std::string& error() const { return error_; }
    void update(const std::filesystem::path& root, std::uint64_t revision, const auto& objects,
                float dt, Vec3 eye={}, float fov=60, Vec3 rotation={}) {
        if (revision_ != revision) {
            actors_.clear();
            assets_.clear();
            revision_ = revision;
        }
        for (auto& [_,res] : assets_) res.used = false;
        error_.clear();
        unsigned count{};
        const CharacterLod::Lens lens(rotation,fov);
        for (unsigned i=0;i<objects.size();++i) {
            if (!objects[i].spatial()) continue;
            for (auto& component : objects[i].components) {
                if (component.type!="Animator") continue;
                auto a = animator(component.fields);
                auto it = assets_.find(a.rig);
                if (it==assets_.end()) {
                    it = assets_.try_emplace(a.rig).first;
                    if (auto result = load(root,a.rig,it->second); !result) it->second.error = result.error();
                }
                auto& res = it->second;
                res.used = true;
                if (!res.error.empty()) { error_ = res.error; continue; }
                if (count==actors_.size()) actors_.emplace_back();
                auto& actor = actors_[count];
                if (actor.resource!=&res || actor.object!=i) actor.clock = {};
                actor.object = i;
                actor.group = a.group;
                actor.resource = &res;
                Transform placement;
                if constexpr (requires { objects[i].placement().transform(); })
                    placement=objects[i].placement().transform();
                actor.lod = policy(objects[i].components);
                actor.coverage=actor.lod.coverage(placement,eye,lens);
                auto choice=actor.lod.choose(placement,eye,lens,true);
                if ((choice.level==CharacterLod::Level::Impostor ||
                     (choice.level==CharacterLod::Level::Reduced && choice.mix)) &&
                    !actor.lod.impostorMaterial[0] && !res.buildAtlas(root))
                    choice=actor.lod.choose(placement,eye,lens,false);
                actor.level=choice.level;
                actor.transition=choice.mix;
                actor.spriteNext=choice.level==CharacterLod::Level::Reduced;
                actor.drawn = false;
                const auto* previous=actor.model;
                actor.model = &res.model(actor.transition && !actor.spriteNext ?
                    CharacterLod::Level::Reduced : actor.level);
                if (actor.transition && !actor.spriteNext) {
                    if (actor.model==&res.source) actor.transition=0;
                    actor.model=&res.source;
                }
                if (actor.model==&res.source && actor.level==CharacterLod::Level::Reduced)
                    actor.level=CharacterLod::Level::Full;
                actor.pose.resize(actor.model->asset.bones.size());
                if (previous!=actor.model && actor.clock.started && !a.playing) {
                    const auto& player=actor.clock.controller.player;
                    const float inputs[]{a.input0,a.input1,a.input2,a.input3};
                    if (!Animation::sample(actor.model->asset,player.target,player.time,actor.pose,inputs)) {
                        error_="Cannot restore paused character pose";
                        continue;
                    }
                }
                if (!actor.clock.advance(actor.model->asset,a,dt,actor.pose,placement)) {
                    error_ = "Check Animator.clip and tree";
                    continue;
                }
                ++count;
            }
        }
        actors_.resize(count);
        std::erase_if(assets_,[](auto& pair){return !pair.second.used;});
        unsigned drawn{};
        for (unsigned i=0;i<objects.size() && count;++i) {
            if (!objects[i].spatial()) continue;
            for (auto& c : objects[i].components) {
                if (c.type!="SkinnedMeshRenderer") continue;
                unsigned group{}, part{};
                bool visible=true;
                const std::string* material{};
                for (auto& f : c.fields) {
                    if (f.name=="group") group=index(f.value);
                    if (f.name=="part") part=index(f.value);
                    if (f.name=="visible") visible=f.value!=0;
                    if (f.name=="material" && f.text) material=&*f.text;
                }
                if (!visible) continue;
                auto actor = std::ranges::find_if(actors_,[&](const auto& item) {
                    return Animation::Playback::matches(item.object,item.group,i,group);
                });
                if (actor==actors_.end()) { error_ = "Skinned mesh needs a matching Animator"; continue; }
                const bool sprite = actor->level==CharacterLod::Level::Impostor;
                if (sprite && actor->drawn) continue;
                auto skin = actor->model->skin(part);
                if (skin.vertices.empty()) { error_ = "SkinnedMeshRenderer.part is outside the model"; continue; }
                if (drawn==meshes.size()) meshes.emplace_back();
                auto& m = meshes[drawn];
                m.object=i;
                m.animator=actor->object;
                m.level=actor->level;
                m.showLod=actor->lod.enabled;
                m.coverage=actor->coverage;
                m.transition=actor->transition;
                m.angle=0;
                m.atlas.reset();
                m.bones=sprite ? 0u : unsigned(actor->pose.size());
                Transform placement;
                if constexpr (requires { objects[i].placement().transform(); })
                    placement=objects[i].placement().transform();
                const auto& atlas=actor->resource->atlas;
                const auto* bounds=atlas && !actor->lod.impostorMaterial[0] ? &atlas->bounds : nullptr;
                if (sprite) {
                    m.vertices.resize(4);
                    if (!actor->lod.billboard(placement,eye,m.vertices,bounds,&m.angle)) {
                        error_="Invalid character sprite transform";
                        continue;
                    }
                    m.material=actor->lod.impostorMaterial;
                    if (bounds) m.atlas=atlas;
                    m.revision=unsigned(revision_) ? unsigned(revision_) : 1;
                    m.indices=CharacterLod::indices;
                    actor->drawn=true;
                    ++drawn;
                    continue;
                }
                m.material = material ? *material : "";
                m.vertices.resize(skin.vertices.size());
                m.indices = skin.indices;
                palette_.resize(skin.joints.size());
                if (!skin.palette(actor->pose,palette_) || !skin.deform(palette_,m.vertices)) {
                    error_ = "Invalid skin palette";
                    continue;
                }
                if (actor->transition) {
                    auto morph=[&] {
                        if (actor->spriteNext)
                            return Animation::CharacterMorph::flatten(m.vertices,skin,actor->model->asset,
                                palette_,actor->lod,bounds,placement,eye,actor->transition);
                        const auto& low=actor->resource->reduced->parts[part];
                        return Animation::CharacterMorph::reduce(m.vertices,low.skin(),low.remap,low.sourceBones,
                            actor->pose,palette_,actor->transition);
                    };
                    if (!morph()) { error_="Invalid LOD transition"; continue; }
                }
                ++drawn;
            }
        }
        meshes.resize(drawn);
    }
};
}
