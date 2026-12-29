#pragma once

#include <Alpha/Engine/Authoring/AssetInput.hpp>
#include <Alpha/Engine/Authoring/TerrainBake.hpp>
#include <Alpha/Engine/Authoring/WorldScene.hpp>
#include <unordered_map>
#include <unordered_set>

namespace Alpha::Engine::Authoring {
class TerrainScene {
    static constexpr std::string_view root = "models/terrain/";

    static std::string_view key(std::string_view model) {
        if (!model.starts_with(root) || !modelPath(model)) return {};
        auto slash = model.rfind('/');
        return slash < root.size() ? std::string_view{} : model.substr(slash+1);
    }
    static std::string rgb(unsigned color) {
        std::string out="#000000";
        for (int i=6;i>=1;--i,color>>=4) out[i]="0123456789abcdef"[color&15];
        return out;
    }
    static void populate(auto& object,const TerrainBake::Object& item,const TerrainBake& bake) {
        object.name=item.name;
        object.parts="Model";
        object.x=item.x;
        object.y=item.y;
        object.z=item.z;
        object.width=object.height=object.depth=100;
        object.model=item.model;
        object.material=item.material;
        object.color=rgb(item.color);
        object.components.push_back({"MeshLod",{{"radius",item.radius}}});
        auto& fields=object.components.back().fields;
        if (item.medium!=item.model) {
            fields.push_back({"medium",0,item.medium});
            fields.push_back({"mediumDistance",bake.mediumDistance});
        }
        if (item.distant!=item.medium) {
            fields.push_back({"distant",0,item.distant});
            fields.push_back({"distantDistance",bake.distantDistance});
        }
        if (item.collision) object.components.push_back({"MeshCollider3D",{{"twoSided",1}}});
    }
    static Status attach(WorldObject& object,std::string_view data,unsigned& remaining) {
        auto layout=model_source::validate(std::as_bytes(std::span(data)));
        if (!layout) return fail(layout.error());
        if (layout->indices/3>remaining) return fail("Too many terrain triangles for world navigation");
        remaining-=unsigned(layout->indices/3);
        auto vertices=data.data()+12;
        auto elements=vertices+sizeof(ModelVertex)*layout->vertices;
        const auto& pose=object.pose;
        Levels::Basis basis(pose.rotation);
        std::vector<Vec3> points;
        points.reserve(layout->vertices);
        Vec3 lo{1.e6f,1.e6f,1.e6f},hi{-1.e6f,-1.e6f,-1.e6f};
        for (unsigned i=0;i<layout->vertices;++i) {
            ModelVertex v;
            std::memcpy(&v,vertices+i*sizeof(v),sizeof(v));
            const auto p=basis.shift(pose.position,pose.scale.x*v.x,pose.scale.y*v.y,pose.scale.z*v.z);
            if (!Physics::query::finite(p) || std::max({std::abs(p.x),std::abs(p.y),std::abs(p.z)})>1.e6f)
                return fail("Terrain model exceeds world bounds");
            lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
            hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
            points.push_back(p);
        }
        using namespace Physics::query;
        object.pose={mul(add(lo,hi),.5f),{},sub(hi,lo)};
        object.role=WalkRole::Floor;
        object.triangles.clear();
        object.triangles.reserve(layout->indices/3);
        for (unsigned i=0;i<layout->indices;i+=3) {
            std::uint32_t corners[3];
            std::memcpy(corners,elements+i*4,sizeof(corners));
            object.triangles.push_back({points[corners[0]],points[corners[1]],points[corners[2]]});
        }
        return {};
    }

public:
    // Materialise ordinary scene components. Match by tile, layer and batch
    // rather than ordinal so repainting a tile cannot silently retarget a joint.
    static Result<std::vector<int>> apply(auto& scene,const TerrainBake& bake,std::span<const int> previousIds={}) {
        using Object=typename std::remove_reference_t<decltype(scene.objects)>::value_type;
        if (bake.objects.empty()) return fail("No baked terrain to apply");
        std::unordered_set<int> used,prior;
        for (int id:previousIds)
            if (id<=0 || !prior.insert(id).second) return fail("Invalid generated terrain ID list");
        std::unordered_map<std::string,int> known;
        bool camera=false;
        for (const auto& object:scene.objects) {
            if (object.id<=0 || !used.insert(object.id).second) return fail("Invalid or duplicate scene object ID");
            camera |= object.hasCamera();
            if (!prior.contains(object.id)) continue;
            auto suffix=key(object.model);
            if (suffix.empty() || object.parent || !object.origin.empty() ||
                !known.emplace(std::string(suffix),object.id).second)
                return fail("Generated terrain was moved or replaced. Check the linked scene");
        }
        if (known.size()!=prior.size()) return fail("Missing terrain objects in the linked scene");

        auto allocate=[&](std::string_view model) -> int {
            unsigned hash=2166136261u;
            for (unsigned char c:model) hash=(hash^c)*16777619u;
            hash &= 0x7fffffffu;
            while (!hash || !used.insert(int(hash)).second) hash=(hash+1)&0x7fffffffu;
            return int(hash);
        };
        std::vector<Object> added;
        std::vector<int> ids;
        std::unordered_set<int> retained;
        for (const auto& item:bake.objects) {
            const auto suffix=key(item.model);
            if (suffix.empty()) return fail("Invalid generated terrain model path");
            auto match=known.find(std::string(suffix));
            int id=match==known.end()?allocate(item.model):match->second;
            if (!retained.insert(id).second) return fail("Duplicate terrain object");
            auto& object=added.emplace_back();
            populate(object,item,bake);
            object.id=id;
            ids.push_back(id);
        }
        auto removed=[&](int id){return prior.contains(id) && !retained.contains(id);};
        for (const auto& object:scene.objects) {
            if (removed(object.parent)) return fail("Reparent children before removing their terrain tile");
            for (const auto& part:object.components)
                if (part.type=="Joint3D" || part.type=="Joint2D")
                    for (const auto& field:part.fields)
                        if (field.name=="connected" && field.value>0 && field.value<=2147483647 &&
                            removed(int(field.value))) return fail("A joint refers to a removed terrain tile");
        }
        if (!camera) {
            auto& eye=added.emplace_back();
            eye.id=allocate("Terrain Camera");
            eye.name="Terrain Camera";
            eye.parts="Empty3D";
            eye.width=eye.height=eye.depth=100;
            eye.color="#ffffff";
            auto cm=[](float n){return std::clamp(int(std::round(n*100)),-100000,100000);};
            eye.x=cm(bake.center.x);
            const float offset=std::max(2.f,bake.extent*.9f);
            eye.y=cm(bake.center.y+offset);
            eye.z=cm(bake.center.z+offset);
            eye.rx=-45;
            eye.components.push_back({"Camera3D",{{"verticalFov",60},{"priority",0}}});
        }
        std::erase_if(scene.objects,[&](const auto& item){return prior.contains(item.id);});
        scene.objects.reserve(scene.objects.size()+added.size());
        for (auto& object:added) scene.objects.push_back(std::move(object));
        return ids;
    }

    // Resolve the actual exported vertices through public asset APIs, so the
    // navigation bake matches transformed terrain, including after a reload.
    static Status prepare(WorldSource& source,const auto& scene,const std::filesystem::path& assets) {
        if (source.flat) return {};
        std::unordered_map<unsigned,std::string_view> models;
        for (const auto& object:scene.objects)
            if (!key(object.model).empty()) models.emplace(unsigned(object.id),object.model);
        unsigned remaining=262144;
        for (auto& object:source.objects) {
            auto match=models.find(object.id);
            if (match==models.end()) continue;
            auto model=match->second;
            if (!key(model).contains("_ground")) {
                object.role=WalkRole::Ignore;
                continue;
            }
            auto path=assetDependency(assets,model,false);
            if (!path) return fail("Missing terrain tile "+std::string(model));
            auto bytes=assetBytes(*path,512*1024);
            if (!bytes) return fail(bytes.error());
            if (auto status=attach(object,*bytes,remaining); !status) return status;
        }
        return {};
    }
};
} // namespace Alpha::Engine::Authoring
