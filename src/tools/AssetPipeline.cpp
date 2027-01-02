#include <Alpha/Contracts/IO.hpp>
#include "import/ImportCache.hpp"
#include "import/SplineImport.hpp"
#include "import/TextureBake.hpp"
#include <Alpha/Engine/Authoring/ImageDecode.hpp>
#include <Alpha/Engine/Authoring/AnimationHeader.hpp>
#include <Alpha/Engine/Authoring/AnimationImport.hpp>
#include <Alpha/Engine/Authoring/CharacterImpostor.hpp>
#include <Alpha/Engine/Authoring/ModelImport.hpp>
#include <Alpha/Engine/StaticMeshLod.hpp>

namespace imports {
using namespace Authoring;

struct Converter {
    Path root;
    Settings options;
    bool compact{};

    Status texture(Batch& batch,const Path& file) const {
        auto source = assetBytes(root/file,64u<<20);
        if (!source) return fail(source.error());
        auto image = decodeImage(*source);
        if (!image) return fail(image.error());
        auto mode = options.textureCompression == "bc" ? TextureEncoding::Bc1 :
                    options.textureCompression == "etc2" ? TextureEncoding::Etc2 : TextureEncoding::Rgba8;
        const auto n = std::size_t(image->width) * image->height * 4;
        auto encoded = texture_levels::bake::texture({image->pixels.get(), n}, image->width, image->height, mode);
        if (encoded.empty()) return fail("Cannot prepare texture levels");
        auto destination = file.lexically_relative("imports").replace_extension(".atex");
        batch.files["assets/"+utf8(destination)] = std::move(encoded);
        return {};
    }

    bool bakeLods() const { return !compact && options.generateLods; }
    void levels(Batch& batch,const ModelImport::Buffer& mesh) const {
        if (!bakeLods() || mesh.indices.size()<StaticMeshLod::minimumIndices ||
            mesh.vertices.size()>options.maxVertices) return;
        const StaticMeshLod source(mesh.vertices,mesh.indices);
        const auto bounds=StaticMeshLod::bounds(mesh.vertices);
        const auto prefix=source.prefix();
        auto count=mesh.indices.size();
        for (unsigned level=1;level<=StaticMeshLod::importedLevels;++level) {
            auto data=source.simplify<ModelImport::Buffer>(bounds,level);
            if (data.indices.empty() || data.indices.size()>=count) continue;
            count=data.indices.size();
            batch.files["assets/"+StaticMeshLod::path(prefix,level)]=data.encode();
        }
    }

    void vertex(ModelVertex& v) const {
        v.x*=float(options.scale);
        v.y*=float(options.scale);
        v.z*=float(options.scale);
        if (options.flipV) v.v=1-v.v;
    }
    Status material(Batch& batch,const std::string& name,std::string bytes) const {
        if (!options.materials) return {};
        auto data=Json::Codec{}.parse(bytes);
        if (!data || !data->getIf<Json::Object>()) return fail("Expected a material JSON object");
        auto& values=*data->getIf<Json::Object>();
        if (!options.textures) values.erase("texture");
        if (auto* key=data->find("texture")) {
            auto* file=key->getIf<std::string>();
            if (!file || (!file->empty() && ModelImport::relative(*file).empty()))
                return fail("Expected an asset-relative material texture");
        }
        auto result=Json::Codec{}.serialize(*data);
        if (!result) return fail(result.error());
        batch.files["assets/"+name]=std::move(*result);
        return {};
    }
    static std::string suffix(unsigned i) { return i ? "_"+std::to_string(i) : ""; }
    using TexturePaths=std::map<unsigned,std::string>;
    static TexturePaths emitImages(Batch& batch,AnimationSource& source,const std::string& stem) {
        TexturePaths names;
        for (auto& [id,image] : source.textures) {
            auto key="textures/"+stem+suffix(id)+std::string(imageExtension(image));
            names.emplace(id,key);
            batch.files["assets/"+key]=std::move(image);
        }
        return names;
    }
    Status paint(Batch& batch,AnimationPart& part,std::string stem,const TexturePaths& images) const {
        if (!options.materials) return {};
        auto& color=part.baseColor;
        auto channel=[](float c){return double(std::isfinite(c) ? std::clamp(c,0.f,1.f) : 1.f);};
        Json::Object properties{{"r",channel(color[0])},{"g",channel(color[1])},
                                {"b",channel(color[2])},{"a",channel(color[3])}};
        if (color[3]<1) properties["blend"]="alpha";
        if (auto it=images.find(part.image);it!=images.end()) properties["texture"]=it->second;
        auto data=Json::Codec{}.serialize(properties);
        if (!data) return fail(data.error());
        part.defaultMaterial="materials/"+stem+".mat";
        batch.files["assets/"+part.defaultMaterial]=std::move(*data);
        return {};
    }
    Status geometry(Batch& batch,ModelImport& model,const std::string& stem) const {
        const auto name="models/"+stem;
        batch.dependencies.insert(batch.dependencies.end(),model.dependencies.begin(),model.dependencies.end());
        if (!model.warning.empty()) Alpha::IO::err()<<stem<<": "<<model.warning<<'\n';
        Json::Array parts;
        unsigned index{};
        for (auto& piece : model.parts) {
            if (!piece.geometry || piece.geometry->vertices.size()>options.maxVertices)
                return fail("Mesh exceeds the platform vertex limit");
            for (auto& v : piece.geometry->vertices) vertex(v);
            auto bytes=piece.geometry->encode();
            if (auto valid=model_source::validate(std::as_bytes(std::span(bytes))); !valid) return fail(valid.error());
            levels(batch,*piece.geometry);
            std::string mesh=name+suffix(index)+".amesh";
            batch.files["assets/"+mesh]=std::move(bytes);
            parts.emplace_back(Json::Object{{"mesh",mesh},{"name",piece.name},
                                            {"material",options.materials ? piece.material : ""}});
            ++index;
        }
        for (auto& file : model.files) {
            if (file.path.ends_with(".mat")) {
                if (auto s=material(batch,file.path,std::move(file.data)); !s) return s;
            } else if (options.materials && options.textures && file.path.starts_with("textures/"))
                batch.files["assets/"+file.path]=std::move(file.data);
        }
        if (!parts.empty()) {
            auto text=Json::Codec{}.serialize(Json::Object{{"parts",std::move(parts)}});
            if (!text) return fail(text.error());
            batch.files["assets/"+name+".model.json"]=std::move(*text);
        }
        return {};
    }
    Status staticMesh(Batch& batch,const std::string& stem,AnimationSource& source) const {
        if (!options.includeModels) return {};
        ModelImport model;
        model.dependencies=source.dependencies;
        std::vector<Animation::Pose> pose(source.asset.bones.size());
        if (!Animation::bind(source.asset,pose)) return fail("Invalid mesh bind transform");
        auto images=emitImages(batch,source,stem);
        unsigned i{};
        for (auto& part : source.parts) {
            auto skin=part.skin();
            auto& piece=model.parts.emplace_back();
            piece.name=part.material;
            auto& data=piece.geometry.emplace();
            data.indices=part.indices;
            data.vertices.resize(part.vertices.size());
            std::vector<Animation::Matrix> palette(part.joints.size());
            if (!skin.palette(pose,palette) || !skin.deform(palette,data.vertices))
                return fail("Invalid glTF mesh transform");
            if (auto s=paint(batch,part,stem+suffix(i++),images); !s) return s;
            piece.material=part.defaultMaterial;
        }
        return geometry(batch,model,stem);
    }
    Status rig(Batch& batch,std::string id,Animation::Asset& asset,AnimationSource& source) const {
        if (id.empty() || id.size()>96 || id.find_first_of("/\\:\r\n")!=id.npos)
            return fail("Expected an animation name of 1 to 96 bytes");
        const auto actorKey=id;
        if (id.size()>72 || id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")!=id.npos)
            id="Animation_"+hash(id);
        if (asset.bones.size()>options.maxBones) return fail("Animation exceeds the platform bone limit");
        if (options.scale!=1) {
            auto scale=[&](Vec3& p){p=Animation::motion::scale(p,float(options.scale));};
            for (auto& b : asset.bones) {
                scale(b.bind.position);
                b.length*=float(options.scale);
            }
            for (auto& clip : asset.clips)
                for (auto& track : clip.tracks)
                    if (track.channel<=Animation::Channel::Z)
                        for (auto& k : track.keys) {
                            k.value*=float(options.scale);
                            k.inSlope*=float(options.scale);
                            k.outSlope*=float(options.scale);
                        }
            for (auto& part : source.parts)
                for (auto& j : part.joints) scale(j.inverse.origin);
        }
        if (auto s=Animation::File::validate(asset); !s) return s;
        batch.dependencies.insert(batch.dependencies.end(),source.dependencies.begin(),source.dependencies.end());
        auto images=emitImages(batch,source,id);
        unsigned i{};
        for (auto& part : source.parts) {
            if (part.vertices.size()>options.maxVertices) return fail("Skin exceeds the platform vertex limit");
            for (auto& v : part.vertices) vertex(v);
            if (options.influences<4)
                for (auto& w : part.weights) {
                    for (unsigned k=0;k<options.influences;++k)
                        for (unsigned n=k+1;n<4;++n)
                            if (w.values[n]>w.values[k]) {
                                std::swap(w.joints[k],w.joints[n]);
                                std::swap(w.values[k],w.values[n]);
                            }
                    for (unsigned k=options.influences;k<4;++k) w.values[k]=0;
                    if (!AnimationSource::normalize(w)) return fail("Empty skin weights");
                }
            if (!compact)
                batch.files["assets/"+AnimationHeader::shaderPath(id,i)]=AnimationImport::shader(unsigned(part.joints.size()));
            if (auto s=paint(batch,part,id+suffix(i),images); !s) return s;
            ++i;
        }
        Animation::CharacterAtlas atlas;
        const auto material="materials/lod/"+id+".mat";
        if (options.generateLods && options.materials && options.textures && !source.parts.empty()) {
            auto decode=[&](unsigned image,std::size_t limit) -> DecodedImage {
                auto file=images.find(image);
                if (file==images.end()) return {};
                auto asset=batch.files.find("assets/"+file->second);
                if (asset==batch.files.end()) return {};
                return decodeImage(asset->second,limit).value_or(DecodedImage{});
            };
            auto baked=CharacterImpostor::bake(asset,source.parts,compact ? 16 : 64,decode);
            if (!baked.rgba.empty()) {
                auto texture="textures/lod/"+id+".bmp";
                auto data=Json::Codec{}.serialize(Json::Object{
                    {"texture",texture},{"blend","alpha"},{"filter","nearest"}});
                if (!data) return fail(data.error());
                batch.files["assets/"+texture]=baked.bitmap();
                batch.files["assets/"+material]=std::move(*data);
                atlas=baked.bounds;
                atlas.material=material.c_str();
            }
        }
        batch.files["animations/"+id+".hpp"]=AnimationHeader::encode(asset,id,source.parts,actorKey,atlas);
        return {};
    }

    Status convert(Batch& batch,const std::string& key) const {
        auto file=path(key), input=root/file;
        if (!local(root,file)) return fail("Expected a local import");
        if (key.starts_with("imports/textures/") && ModelImport::image(file)) return texture(batch,file);
        if (key.ends_with(".anim.json")) {
            auto bytes=assetBytes(input,16u<<20);
            if (!bytes) return fail(bytes.error());
            auto asset=Animation::File::decode(*bytes);
            if (!asset) return fail(asset.error());
            auto name=utf8(file.stem().stem());
            AnimationSource data;
            if (!asset->skinSource.empty()) {
                auto parsed=AnimationImport::rebind(root,*asset,options.materials && options.textures);
                if (!parsed) return fail(parsed.error());
                data=std::move(*parsed);
                batch.linked=asset->skinSource;
            }
            return rig(batch,name,*asset,data);
        }
        auto extension=AnimationImport::extension(file);
        auto relative=file.lexically_relative(key.starts_with("imports/") ? "imports" : "assets/models");
        if (key.starts_with("imports/models/")) relative=file.lexically_relative("imports/models");
        if (key.starts_with("imports/materials/")) relative=file.lexically_relative("imports/materials");
        auto stem=utf8(relative.replace_extension());
        if (AnimationImport::accepts(file) && (extension!=".fbx" || !key.starts_with("assets/models/"))) {
            auto source=AnimationImport::model(root,key,options.fps ? options.fps : 30,
                                               options.materials && options.textures);
            if (!source) return fail(source.error());
            if (source->staticMesh && !source->parts.empty() && !key.starts_with("animation-sources/"))
                return staticMesh(batch,stem,*source);
            if (!source->parts.empty() || key.starts_with("animation-sources/"))
                return rig(batch,utf8(file.stem()),source->asset,*source);
            if (extension!=".fbx") return fail("Expected a skinned glTF model");
        }
        if (extension==".mat") {
            auto bytes=assetBytes(input,16u<<20);
            if (!bytes) return fail(bytes.error());
            return material(batch,"materials/"+stem+".mat",std::move(*bytes));
        }
        if (!options.includeModels && extension!=".mtl") return {};
        const bool raw=bakeLods() && key.starts_with("assets/models/");
        ModelImport::Buffer unsplit;
        auto model=ModelImport::read(input,"models/"+stem+extension,true,raw ? &unsplit : nullptr);
        if (!model) return fail(model.error());
        if (raw) {
            if (!unsplit.indices.empty()) levels(batch,unsplit);
            else if (extension==".amesh" || options.scale!=1 || options.flipV)
                levels(batch,*model->parts.front().geometry);
            // Authored binaries are copied by SyncAssets. Never transform them.
            if (extension==".amesh") return {};
        }
        return geometry(batch,*model,stem);
    }
};

Status run(const Path& root,const Path& output,Text platform,const Path& executable) {
    std::error_code ec;
    if (!fs::is_directory(root,ec) || fs::is_symlink(output,ec) || output==root)
        return fail("Expected separate project and build directories");
    for (auto folder : {"assets","src","imports","animation-sources"}) {
        auto relative=output.lexically_relative(root/folder);
        if (!relative.empty() && *relative.begin()!="..") return fail("Build outputs overlap project sources");
    }
    Converter converter{root,{},platform=="ps1"};
    if (auto s=converter.options.read(root,platform); !s) return s;
    const auto& o=converter.options;
    auto profile=Json::Codec{}.serialize(Json::Array{platform,o.scale,o.flipV,o.textures,o.materials,o.includeModels,
                                                    o.fps,o.maxVertices,o.maxBones,o.influences,o.generateLods,
                                                    o.textureCompression});
    if (!profile) return fail(profile.error());
    Cache cache(root,output,"v1:"+digest(executable)+":"+*profile);
    if (auto status=SplineImport::run(root,cache); !status) return status;
    std::vector<std::string> clips,others;
    for (std::string folder : {"assets/animations","animation-sources","imports","assets/models"}) {
        if (folder=="assets/models" && !o.includeModels) continue;
        if (!local(root,folder)) return fail("Symlink in import directory");
        auto dir=root/folder;
        if (!fs::exists(dir,ec) && !ec) continue;
        for (fs::recursive_directory_iterator it(dir,ec),end; !ec && it!=end;it.increment(ec)) {
            if (it->is_symlink(ec) || ec) return fail("Symlink in import directory");
            if (!it->is_regular_file(ec)) continue;
            const auto& full=it->path();
            auto key=utf8(full.lexically_relative(root));
            if (key.find_first_of("\r\n;\\")!=key.npos) return fail("Unsupported import file name");
            if (key.starts_with("imports/textures/") && ModelImport::image(full)) {
                if (o.textures && !converter.compact && platform!="megadrive" && platform!="dos" && platform!="win98")
                    others.push_back(std::move(key));
            } else if (key.ends_with(".anim.json")) clips.push_back(key);
            else if (folder!="assets/animations") {
                auto ext=AnimationImport::extension(full);
                if (folder=="assets/models") {
                    if (ext==".amesh" && converter.bakeLods()) {
                        others.push_back(std::move(key));
                        continue;
                    }
                    // Drop/import may already have split the model into editable assets.
                    if (ext!=".obj" && ext!=".fbx" && ext!=".glb" && ext!=".gltf") continue;
                    auto split=ModelImport::directory(utf8(full.lexically_relative(root/"assets")));
                    if (fs::is_directory(dir/split,ec)) continue;
                    ec.clear();
                }
                if (AnimationImport::accepts(full) || (folder!="animation-sources" &&
                    (ext==".obj" || ext==".mtl" || ext==".mat" || ext==".amesh")))
                    others.push_back(std::move(key));
            }
        }
        if (ec) return fail("Cannot enumerate imports in "+folder);
    }
    for (auto* list : {&clips,&others}) {
        std::ranges::sort(*list);
        for (auto& file : *list)
            if (auto s=cache.cook(file,[&](Batch& out){return converter.convert(out,file);}); !s)
                return fail(file+": "+s.error());
    }
    return cache.finish();
}
}

int importAssets(const char* root,const char* output,const char* platform,const char* executable) {
    auto result=imports::run(imports::fs::absolute(root).lexically_normal(),
                             imports::fs::absolute(output).lexically_normal(),platform,executable);
    if (result) return 0;
    Alpha::IO::err()<<"Asset import: "<<result.error()<<'\n';
    return 1;
}

#ifdef ALPHA_IMPORT_STANDALONE
int main(int argc,char** argv) {
    return argc==5 ? importAssets(argv[2],argv[3],argv[4],argv[0]) : 1;
}
#endif
