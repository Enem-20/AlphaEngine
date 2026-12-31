#pragma once
#include <Alpha/Engine/Authoring/AnimationGLTF.hpp>
#include <Alpha/Engine/Authoring/AnimationFBX.hpp>

namespace Alpha::Engine::Authoring {
struct AnimationImport {
    using Path = std::filesystem::path;
    static std::string extension(const Path& path) {
        auto ext = path.extension().u8string();
        for (auto& c : ext) if (c>='A' && c<='Z') c += 'a'-'A';
        return {ext.begin(),ext.end()};
    }
    static bool accepts(const Path& path) {
        auto ext = extension(path);
        return ext==".fbx" || ext==".gltf" || ext==".glb";
    }
    static Result<AnimationSource> load(const Path& assets, const Path& relative, unsigned fps = 30, bool textures=false) {
        if (!accepts(relative) || relative.has_root_path() || relative.empty())
            return fail("Choose a local FBX, glTF or GLB asset");
        std::error_code ec;
        Path file = assets;
        if (std::filesystem::is_symlink(file,ec) || ec) return fail("Missing local assets directory");
        for (auto& part : relative) {
            auto value = part.u8string();
            if (part==".." || value.find(u8':')!=value.npos || value.find(char8_t{})!=value.npos)
                return fail("Invalid animation source path");
            file /= part;
            if (std::filesystem::is_symlink(file,ec) || ec) return fail("Missing local model");
        }
        auto bytes = AnimationSource::bytes(file);
        if (!bytes) return fail(bytes.error());
        auto result = extension(file)==".fbx" ? AnimationFBX::read(*bytes,fps,file.parent_path(),textures) :
                                                 AnimationGLTF::read(*bytes,file.parent_path(),fps,textures);
        if (result) result->dependencies.push_back(file);
        if (result && !result->parts.empty()) {
            auto text = relative.generic_u8string();
            result->asset.skinSource.assign(text.begin(),text.end());
        }
        return result;
    }

    static Result<AnimationSource> model(const Path& project,std::string_view key,unsigned fps,bool textures=false) {
        auto sep = key.find('/');
        if (sep == key.npos || (key.substr(0,sep)!="animation-sources" &&
            key.substr(0,sep)!="assets" && key.substr(0,sep)!="imports"))
            return fail("Choose a model under animation-sources, imports or assets");
        auto path = key.substr(sep+1);
        auto result = load(project/std::string(key.substr(0,sep)),std::u8string(path.begin(),path.end()),fps,textures);
        if (result && !result->parts.empty()) result->asset.skinSource = key;
        return result;
    }

    static Result<AnimationSource> rebind(const Path& project,const Animation::Asset& asset,bool textures=false) {
        auto source = model(project,asset.skinSource,asset.fps,textures);
        if (!source) return fail(source.error());
        if (source->parts.empty() || source->asset.bones.size()!=asset.bones.size())
            return fail("Skin or skeleton changed. Reimport before export");
        const auto& imported=source->asset.bones;
        if (std::ranges::equal(asset.bones,imported,[](const auto& a,const auto& b) {
            return a.name==b.name && a.parent==b.parent;
        })) return source;

        // A DCC exporter may visit sibling branches in a different order. Only
        // palette entries address bones directly. Vertex weights address slots
        // in each mesh's palette and must not be permuted with the skeleton.
        std::vector<unsigned> target(imported.size());
        for (unsigned i=0;i<imported.size();++i) {
            const auto& bone=imported[i];
            const auto index=asset.bone(bone.name);
            if (index<0) return fail("Skin bone not found in animation: "+bone.name);
            const int parent=bone.parent<0 ? -1 : int(target[bone.parent]);
            if (asset.bones[index].parent!=parent)
                return fail("Skin hierarchy changed at bone: "+bone.name);
            target[i]=unsigned(index);
        }
        for (auto& part:source->parts)
            for (auto& joint:part.joints) joint.bone=target[joint.bone];
        source->asset=asset;
        return source;
    }

    static std::string shader(unsigned jointCount) {
        if (!jointCount || jointCount>256) return {};
        return "#include \"AlphaEngine.slangh\"\nuniform float4 skinRows["+std::to_string(3*jointCount)+R"(];
struct VertexAttributes {
    float4 alphaSkinJoints;
    float4 weights;
};
void deform(inout float3 p, inout float3 n, inout float2 uv, VertexAttributes skin) {
    float4 x = 0, y = 0, z = 0;
    [unroll] for (int i=0; i<4; ++i) {
        int row = 3 * int(skin.alphaSkinJoints[i]);
        x += skin.weights[i] * skinRows[row];
        y += skin.weights[i] * skinRows[row+1];
        z += skin.weights[i] * skinRows[row+2];
    }
    float4 v = float4(p,1);
    p = float3(dot(x,v),dot(y,v),dot(z,v));
    n = float3(dot(x.xyz,n),dot(y.xyz,n),dot(z.xyz,n));
    n *= rsqrt(max(dot(n,n),1e-12));
}
float4 shade(float2 uv, float4 tint) {
    return tint * albedo.Sample(uv);
}
)";
    }
};
}
