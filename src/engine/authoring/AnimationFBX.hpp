#pragma once
#include <Alpha/Engine/Authoring/AnimationSource.hpp>
#include <ufbx.h>
#include <memory>

namespace Alpha::Engine::Authoring {
class AnimationFBX {
    static Vec3 point(ufbx_vec3 v) { return {float(v.x),float(v.y),float(v.z)}; }
    static Transform convert(ufbx_transform x) {
        return {point(x.translation),point(ufbx_quat_to_euler(x.rotation,UFBX_ROTATION_ORDER_XYZ)),point(x.scale)};
    }
    static bool mesh(AnimationSource& source, const ufbx_mesh& mesh, const std::vector<int>& ids) {
        auto& skin = *mesh.skin_deformers.data[0];
        if (!mesh.vertex_position.exists || !mesh.vertex_normal.exists ||
            mesh.num_indices > AnimationSource::maxVertices || skin.clusters.count > 256 ||
            !mesh.num_triangles || !source.reservePart(mesh.num_indices,mesh.num_triangles*3)) return false;
        AnimationPart result;
        for (auto cluster : skin.clusters) {
            auto m = cluster->geometry_to_bone;
            if (!cluster->bone_node || ids[cluster->bone_node->typed_id] < 0) return false;
            result.joints.push_back({unsigned(ids[cluster->bone_node->typed_id]),
                {point(m.cols[0]),point(m.cols[1]),point(m.cols[2]),point(m.cols[3])}});
        }
        for (std::size_t i=0; i<mesh.num_indices; ++i) {
            auto vertex = mesh.vertex_indices.data[i];
            if (vertex >= skin.vertices.count) return false;
            auto influences = skin.vertices.data[vertex];
            auto& weights = result.weights.emplace_back();
            for (unsigned j=0; j<std::min(4u,influences.num_weights); ++j) {
                auto w = skin.weights.data[influences.weight_begin+j];
                if (w.cluster_index >= result.joints.size()) return false;
                weights.joints[j] = std::uint8_t(w.cluster_index);
                weights.values[j] = float(w.weight);
            }
            if (!AnimationSource::normalize(weights)) return false;
            Vec3 p = point(ufbx_get_vertex_vec3(&mesh.vertex_position,i));
            Vec3 n = point(ufbx_get_vertex_vec3(&mesh.vertex_normal,i));
            auto uv = mesh.vertex_uv.exists ? ufbx_get_vertex_vec2(&mesh.vertex_uv,i) : ufbx_vec2{};
            result.vertices.push_back({p.x,p.y,p.z,n.x,n.y,n.z,float(uv.x),float(uv.y)});
        }
        // FBX attributes are indexed by face corner. Each corner belongs to one material.
        std::vector<unsigned> local(mesh.num_indices,~0u);
        std::size_t count{};
        for (auto slot : mesh.material_parts) {
            if (!slot.num_triangles) continue;
            if (source.parts.size() >= 1024) return false;
            auto& part = source.parts.emplace_back();
            if (slot.index < mesh.materials.count) {
                auto& mat = *mesh.materials.data[slot.index];
                auto name = mat.name;
                if (mat.pbr.base_color.has_value) {
                    auto rgb=mat.pbr.base_color.value_vec3;
                    part.baseColor[0]=float(rgb.x);
                    part.baseColor[1]=float(rgb.y);
                    part.baseColor[2]=float(rgb.z);
                }
                if (mat.pbr.opacity.has_value) part.baseColor[3]=float(mat.pbr.opacity.value_real);
                auto* texture=mat.pbr.base_color.texture ? mat.pbr.base_color.texture : mat.fbx.diffuse_color.texture;
                if (texture) part.image=texture->typed_id;
                if (name.length) part.material.assign(name.data,std::min<std::size_t>(96,name.length));
            }
            part.joints = result.joints;
            part.indices.resize(slot.num_triangles*3);
            std::size_t at{};
            for (auto index : slot.face_indices) {
                auto face = mesh.faces.data[index];
                if (face.num_indices < 3) continue;
                if (face.num_indices-2 > (part.indices.size()-at)/3) return false;
                at += 3*ufbx_triangulate_face(part.indices.data()+at,part.indices.size()-at,&mesh,face);
            }
            if (at != part.indices.size()) return false;
            for (auto& i : part.indices) {
                if (i >= local.size()) return false;
                if (local[i] == ~0u) {
                    local[i] = unsigned(part.vertices.size());
                    part.vertices.push_back(result.vertices[i]);
                    part.weights.push_back(result.weights[i]);
                }
                i = local[i];
            }
            count += slot.num_triangles;
        }
        return count == mesh.num_triangles;
    }

    static bool sample(AnimationSource& result, const ufbx_anim_stack& stack,
                       const std::vector<ufbx_node*>& nodes, unsigned& budget) {
        using namespace Animation;
        double start = stack.time_begin, duration = stack.time_end - start;
        if (!(duration >= 0 && duration <= 3600 && std::isfinite(start))) return false;
        auto& a = result.asset;
        auto name = AnimationSource::unique(a.clips,{stack.name.data,stack.name.length},"Take");
        float length = std::max(1.f/a.fps,float(duration));
        auto frames = unsigned(std::ceil(length*a.fps));
        if ((frames+1)*nodes.size() > budget) return false;
        budget -= unsigned((frames+1)*nodes.size());
        auto& clip = a.clips.emplace_back(std::move(name),length,true);
        for (unsigned i=0; i<nodes.size(); ++i) {
            std::array<std::vector<Animation::Key>,9> keys;
            auto previous = a.bones[i].bind;
            for (unsigned frame=0; frame<=frames; ++frame) {
                float time = frame == frames ? length : frame * length / frames;
                auto local = convert(ufbx_evaluate_transform(stack.anim,nodes[i],start+time));
                AnimationSource::unwrap(local.rotation,previous.rotation);
                for (unsigned c=0; c<9; ++c) {
                    float value = component(local,Channel(c));
                    auto& series = keys[c];
                    if (series.size() >= 2 && series.back().value == value && series[series.size()-2].value == value)
                        series.pop_back();
                    series.push_back({time,value,Curve::Linear});
                }
                previous = local;
            }
            for (unsigned c=0; c<9; ++c) {
                auto& series = keys[c];
                if (series.size()==2 && series.front().value == series.back().value) {
                    if (series[0].value == component(a.bones[i].bind,Channel(c))) continue;
                    series.pop_back();
                }
                clip.tracks.push_back({i,Channel(c),std::move(series)});
            }
        }
        return true;
    }

  public:
    static Result<AnimationSource> read(std::string_view file, unsigned fps = 30,
                                        const std::filesystem::path& directory={}, bool textures=false) {
        if (file.size() > AnimationSource::byteBudget || !fps || fps > 240) return fail("Invalid FBX size or frame rate");
        ufbx_load_opts opts{};
        opts.file_format = UFBX_FILE_FORMAT_FBX;
        opts.temp_allocator.memory_limit = opts.result_allocator.memory_limit = 4 * AnimationSource::byteBudget;
        opts.node_depth_limit = 256;
        opts.index_error_handling = UFBX_INDEX_ERROR_HANDLING_ABORT_LOADING;
        opts.generate_missing_normals = true;
        opts.ignore_embedded = !textures;
        opts.load_external_files = false;
        opts.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_HELPER_NODES;
        opts.open_file_cb.fn = [](void*,ufbx_stream*,const char*,std::size_t,const ufbx_open_file_info*) { return false; };
        ufbx_error error{};
        std::unique_ptr<ufbx_scene,decltype(&ufbx_free_scene)> scene{
            ufbx_load_memory(file.data(),file.size(),&opts,&error),ufbx_free_scene};
        if (!scene) {
            char message[256]{};
            ufbx_format_error(message,sizeof(message),&error);
            return fail(message);
        }
        if (scene->nodes.count > Animation::File::maxBones+1 || scene->anim_stacks.count > Animation::File::maxClips)
            return fail("Too many FBX nodes or clips");
        AnimationSource result;
        auto& a = result.asset;
        a.spatial = true;
        a.fps = fps;
        std::vector<int> ids(scene->nodes.count,-1);
        std::vector<ufbx_node*> nodes;
        for (auto node : scene->nodes) {
            if (node == scene->root_node) continue;
            int parent = node->parent ? ids[node->parent->typed_id] : -1;
            ids[node->typed_id] = int(nodes.size());
            nodes.push_back(node);
            auto name = AnimationSource::unique(a.bones,{node->name.data,node->name.length},"Node");
            float length = node->bone ? float(node->bone->relative_length) : 1.f;
            a.bones.push_back({std::move(name),parent,convert(node->local_transform),length > 0 ? length : 1.f});
        }
        unsigned budget = 262144;
        for (auto stack : scene->anim_stacks)
            if (!sample(result,*stack,nodes,budget)) return fail("Invalid or oversized FBX animation");
        for (auto geometry : scene->meshes) {
            if (!geometry->skin_deformers.count) continue;
            if (!mesh(result,*geometry,ids)) return fail("Invalid FBX skin or weights");
        }
        if (textures) {
            auto loaded=result.loadTextures([&](unsigned id,std::size_t limit)->Result<std::string>{
                if (id>=scene->textures.count) return fail("Invalid FBX texture index");
                auto& texture=*scene->textures.data[id];
                if (texture.content.size) {
                    if (texture.content.size>limit) return fail("Oversized embedded FBX texture");
                    return std::string(static_cast<const char*>(texture.content.data),texture.content.size);
                }
                auto name=texture.relative_filename.length ? texture.relative_filename : texture.filename;
                if (!name.length) return fail("Missing FBX texture path");
                return result.external(directory,{name.data,name.length},false,limit);
            });
            if (!loaded) return fail(loaded.error());
        }
        return std::move(result).finish();
    }
};
}
