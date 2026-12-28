#pragma once
#include <Alpha/Engine/Authoring/AnimationSource.hpp>
#include <bit>
#include <cstring>

namespace Alpha::Engine::Authoring {
// Bound every view before reading any component. Support the unsigned and float streams used by skins.
class AnimationGLTF {
    using Data = AnimationSource;
    using Value = Json::Value;
    using Array = Json::Array;
    using Path = std::filesystem::path;
    static constexpr unsigned missing = ~0u;
    Value root_;
    std::vector<std::string> buffers_;
    std::vector<unsigned> ids_;
    Data data_;
    unsigned keyBudget_ = Animation::File::maxKeys;

    static const Value& field(const Value& v, std::string_view key) {
        static const Value null;
        auto p = v.find(key);
        return p ? *p : null;
    }
    static const Array& array(const Value& v, std::string_view key) {
        static const Array empty;
        auto p = field(v,key).getIf<Array>();
        return p ? *p : empty;
    }
    static unsigned index(const Value& entry) {
        auto p = entry.getIf<std::int64_t>();
        return p && *p >= 0 && *p < missing ? unsigned(*p) : missing;
    }
    static unsigned number(const Value& v, std::string_view key, unsigned fallback = missing) {
        auto p = v.find(key);
        return p ? index(*p) : fallback;
    }
    static std::string_view text(const Value& v, std::string_view key) {
        auto p = field(v,key).getIf<std::string>();
        return p ? std::string_view(*p) : std::string_view{};
    }
    static unsigned word(const char* p, unsigned size = 4) {
        unsigned value{};
        for (unsigned i=0; i<size; ++i) value |= unsigned(std::uint8_t(p[i])) << (i*8);
        return value;
    }
    static bool base64(std::string_view in, std::string& out, unsigned length) {
        constexpr std::string_view table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        if (in.size() != ((length+2)/3)*4) return false;
        unsigned bits{}, buffer{};
        out.reserve(length);
        for (char c : in) {
            if (c == '=' && out.size() == length) continue;
            auto v = table.find(c);
            if (v == table.npos) return false;
            buffer = (buffer<<6) | unsigned(v);
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                out.push_back(char((buffer >> bits) & 255));
            }
        }
        return out.size() == length;
    }
    bool buffers(std::string_view binary, const Path& directory) {
        std::size_t remaining = Data::byteBudget;
        auto& list = array(root_,"buffers");
        if (list.size() > 256) return false;
        for (auto& item : list) {
            auto length = number(item,"byteLength");
            if (!length || length > remaining) return false;
            remaining -= length;
            auto uri = text(item,"uri");
            auto& result = buffers_.emplace_back();
            if (uri.empty()) {
                if (buffers_.size() != 1 || binary.size()<length || binary.size()>length+3) return false;
                result.assign(binary.substr(0,length));
            } else if (uri.starts_with("data:")) {
                auto marker = uri.find(";base64,");
                if (marker == uri.npos || !base64(uri.substr(marker+8),result,length)) return false;
            } else {
                auto bytes = data_.external(directory,uri,true,length);
                if (!bytes || bytes->size() != length) return false;
                result = std::move(*bytes);
            }
        }
        return true;
    }
    Result<std::string> image(const Path& directory,unsigned id,std::size_t limit) {
        auto& images=array(root_,"images");
        if (id>=images.size()) return fail("Invalid glTF image reference");
        auto& entry=images[id];
        if (entry.find("uri")) {
            if (entry.find("bufferView")) return fail("Conflicting glTF image sources");
            auto uri=text(entry,"uri");
            if (!uri.starts_with("data:")) return data_.external(directory,uri,true,limit);
            auto marker=uri.find(";base64,");
            if (marker==uri.npos) return fail("Expected base64 image URI");
            auto encoded=uri.substr(marker+8);
            if (encoded.empty() || encoded.size()%4) return fail("Invalid glTF image encoding");
            auto size=encoded.size()/4*3-encoded.ends_with('=')-encoded.ends_with("==");
            std::string bytes;
            if (size>limit || !base64(encoded,bytes,unsigned(size))) return fail("Invalid or oversized glTF image");
            return bytes;
        }
        auto& views=array(root_,"bufferViews");
        auto view=number(entry,"bufferView");
        if (view>=views.size()) return fail("Invalid glTF image view");
        auto& source=views[view];
        auto buffer=number(source,"buffer");
        auto offset=number(source,"byteOffset",0);
        auto length=number(source,"byteLength");
        if (buffer>=buffers_.size() || !length || length>limit || offset>buffers_[buffer].size() ||
            length>buffers_[buffer].size()-offset || source.find("byteStride"))
            return fail("Invalid glTF image buffer range");
        return buffers_[buffer].substr(offset,length);
    }
    struct Stream {
        const char* data{};
        unsigned count{}, step{}, bytes{}, kind{};
        bool normalized{};
        float value(unsigned row, unsigned col=0) const {
            auto n = word(data + row*step + col*bytes,bytes);
            if (kind == 5126) return std::bit_cast<float>(n);
            return normalized ? float(n)/(bytes == 1 ? 255.f : 65535.f) : float(n);
        }
        Vec3 vector(unsigned row, unsigned offset=0) const {
            return {value(row,offset),value(row,offset+1),value(row,offset+2)};
        }
    };
    bool stream(Stream& out, unsigned id, std::string_view type, bool floating = true) const {
        auto& accessors = array(root_,"accessors");
        auto& views = array(root_,"bufferViews");
        if (id >= accessors.size()) return false;
        auto& a = accessors[id];
        auto v = number(a,"bufferView");
        if (v >= views.size() || text(a,"type") != type || a.find("sparse")) return false;
        auto& view = views[v];
        unsigned buffer = number(view,"buffer");
        if (buffer >= buffers_.size()) return false;
        auto& data = buffers_[buffer];
        auto count = number(a,"count"), kind = number(a,"componentType");
        if (!count || count > Data::maxVertices*6 || (floating && kind != 5126)) return false;
        unsigned bytes = kind==5121 ? 1 : kind==5123 ? 2 : kind==5125 || kind==5126 ? 4 : 0;
        if (!bytes) return false;
        unsigned cols = type == "MAT4" ? 16 : type == "VEC4" ? 4 : type=="VEC3" ? 3 : type=="VEC2" ? 2 : 1;
        auto width = bytes*cols;
        auto stride = number(view,"byteStride",width);
        auto size = number(view,"byteLength"), base = number(view,"byteOffset",0), offset = number(a,"byteOffset",0);
        bool norm = field(a,"normalized") == Value(true);
        if ((norm && bytes == 4) || stride < width || stride > 252 || stride % bytes ||
            base > data.size() || size > data.size()-base || offset > size ||
            (count-1)*stride+width > size-offset) return false;
        out = {data.data()+base+offset,count,stride,bytes,kind,norm};
        return true;
    }
    static bool read(const Value& node, const char* key, float* result, unsigned count) {
        auto& values = array(node,key);
        if (values.size() != count) return false;
        for (unsigned i=0;i<count;++i) {
            if (auto n=values[i].getIf<double>()) result[i]=float(*n);
            else if (auto n=values[i].getIf<std::int64_t>()) result[i]=float(*n);
            else return false;
            if (!std::isfinite(result[i])) return false;
        }
        return true;
    }
    static bool rotation(const float* q, Vec3& xyz) {
        float x=q[0],y=q[1],z=q[2],w=q[3], d=x*x+y*y+z*z+w*w;
        if (!(d>1e-10f) || !std::isfinite(d)) return false;
        float s=2/d;
        xyz = Animation::motion::euler({{1-s*(y*y+z*z), s*(x*y+z*w), s*(x*z-y*w)},
                                       {s*(x*y-z*w), 1-s*(x*x+z*z), s*(y*z+x*w)},
                                       {s*(x*z+y*w), s*(y*z-x*w), 1-s*(x*x+y*y)}});
        return true;
    }
    static bool transform(const Value& node, Transform& t) {
        float v[16];
        if (node.find("matrix")) {
            using namespace Animation::motion;
            if (!read(node,"matrix",v,16)) return false;
            Vec3 x{v[0],v[1],v[2]}, y{v[4],v[5],v[6]}, z{v[8],v[9],v[10]};
            t.position = {v[12],v[13],v[14]};
            t.scale = {std::sqrt(dot(x,x)),std::sqrt(dot(y,y)),std::sqrt(dot(z,z))};
            if (dot(cross(x,y),z) < 0) {
                t.scale.x *= -1;
                x = scale(x,-1);
            }
            t.rotation = euler({unit(x),unit(y),unit(z)});
            return true;
        }
        if (node.find("rotation") && (!read(node,"rotation",v,4) || !rotation(v,t.rotation))) return false;
        if (node.find("translation")) {
            if (!read(node,"translation",v,3)) return false;
            t.position = {v[0],v[1],v[2]};
        }
        if (node.find("scale")) {
            if (!read(node,"scale",v,3)) return false;
            t.scale = {v[0],v[1],v[2]};
        }
        return true;
    }
    bool skeleton() {
        auto& nodes = array(root_,"nodes");
        auto& bones = data_.asset.bones;
        if (nodes.empty() || nodes.size()>Animation::File::maxBones) return false;
        ids_.resize(nodes.size(),missing);
        std::vector<int> parents(nodes.size(),-1);
        for (unsigned i=0; i<nodes.size(); ++i) for (auto& child : array(nodes[i],"children")) {
            auto j = index(child);
            if (j>=nodes.size() || parents[j]!=-1) return false;
            parents[j]=int(i);
        }
        while (bones.size()<nodes.size()) {
            auto previous = bones.size();
            for (unsigned i=0; i<nodes.size(); ++i) {
                if (ids_[i]!=missing || (parents[i]>=0 && ids_[parents[i]]==missing)) continue;
                auto name = Data::unique(bones,text(nodes[i],"name"),"Node");
                ids_[i]=unsigned(bones.size());
                Transform t;
                if (!transform(nodes[i],t)) return false;
                int parent = parents[i]<0 ? -1 : int(ids_[parents[i]]);
                bones.push_back({std::move(name),parent,t});
            }
            if (previous == bones.size()) return false;
        }
        return true;
    }
    bool tracks(const Stream& times, const Stream& values, Animation::Asset::Clip& clip,
                unsigned bone, Animation::Channel first, std::string_view interpolation) {
        using namespace Animation;
        bool cubic = interpolation=="CUBICSPLINE", step = interpolation=="STEP", rot = first==Channel::Pitch;
        if ((!cubic && !step && !interpolation.empty() && interpolation!="LINEAR") ||
            times.count > keyBudget_/3 || values.count != times.count*(cubic ? 3 : 1)) return false;
        unsigned at = unsigned(clip.tracks.size());
        for (unsigned c=0;c<3;++c)
            clip.tracks.push_back({bone,Channel(unsigned(first)+c),{}});
        Vec3 previous = data_.asset.bones[bone].bind.rotation;
        for (unsigned k=0; k<times.count; ++k) {
            float start = times.value(k);
            if (!(start>=0 && start<=3600 && (!k || times.value(k-1)<start))) return false;
            clip.duration = std::max(clip.duration,start);
            unsigned row = cubic ? 3*k+1 : k;
            if (!rot) {
                if (keyBudget_<3) return false;
                for (unsigned c=0;c<3;++c)
                    clip.tracks[at+c].keys.push_back({start,values.value(row,c),
                        step ? Curve::Step : cubic ? Curve::Hermite : Curve::Linear,
                        cubic ? values.value(row-1,c) : 0,cubic ? values.value(row+1,c) : 0});
                keyBudget_ -= 3;
                continue;
            }
            float dt = k+1<times.count ? times.value(k+1)-start : 0;
            if (!(dt >= 0 && dt <= 3600)) return false;
            unsigned samples = step ? 1u : std::max(1u,unsigned(std::ceil(dt*data_.asset.fps)));
            if (samples > keyBudget_/3) return false;
            keyBudget_ -= 3*samples;
            for (unsigned n=0;n<samples;++n) {
                float t = float(n)/samples, q[4];
                float dot{};
                if (n && !cubic)
                    for (unsigned j=0;j<4;++j) dot += values.value(row,j)*values.value(row+1,j);
                float angle = std::acos(std::min(1.f,std::abs(dot)));
                for (unsigned j=0;j<4;++j) {
                    float a = values.value(row,j);
                    if (!n) q[j] = a;
                    else if (cubic) q[j] = a+(values.value(row+3,j)-a)*t*t*(3-2*t)+
                        dt*t*(1-t)*((1-t)*values.value(row+1,j)-t*values.value(row+2,j));
                    else {
                        float b = (dot<0 ? -1 : 1)*values.value(row+1,j);
                        q[j] = angle<.001f ? a+(b-a)*t :
                            (a*std::sin((1-t)*angle)+b*std::sin(t*angle))/std::sin(angle);
                    }
                }
                Vec3 xyz;
                if (!rotation(q,xyz)) return false;
                Data::unwrap(xyz,previous);
                previous = xyz;
                unsigned c=0;
                for (auto value : {xyz.x,xyz.y,xyz.z})
                    clip.tracks[at+c++].keys.push_back({start+t*dt,value,step ? Curve::Step : Curve::Linear});
            }
        }
        return true;
    }
    bool clips() {
        using namespace Animation;
        auto& animations = array(root_,"animations");
        if (animations.size() > File::maxClips) return false;
        for (auto& animation : animations) {
            auto& out = data_.asset.clips;
            auto name = Data::unique(out,text(animation,"name"),"Clip");
            auto& clip = out.emplace_back(std::move(name),.001f,true);
            auto& samplers = array(animation,"samplers");
            for (auto& channel : array(animation,"channels")) {
                auto& target = field(channel,"target");
                auto node=number(target,"node"), sampler=number(channel,"sampler");
                auto path = text(target,"path");
                if (path=="weights") continue;
                if (node>=ids_.size() || sampler>=samplers.size()) return false;
                auto& s=samplers[sampler];
                Channel first;
                if (path=="translation") first=Channel::X;
                else if (path=="scale") first=Channel::ScaleX;
                else if (path=="rotation") first=Channel::Pitch;
                else return false;
                Stream input, output;
                if (!stream(input,number(s,"input"),"SCALAR") ||
                    !stream(output,number(s,"output"),path=="rotation" ? "VEC4" : "VEC3") ||
                    !tracks(input,output,clip,ids_[node],first,text(s,"interpolation"))) return false;
            }
        }
        return true;
    }
    bool mesh(const Value& skin,const Value& primitive,unsigned rigid) {
        Stream bind,position,normal,uv,joint,weight,indices;
        auto& part = data_.parts.emplace_back();
        if (primitive.find("material")) {
            auto& materials = array(root_,"materials");
            auto id = number(primitive,"material");
            if (id >= materials.size()) return false;
            part.material = text(materials[id],"name").substr(0,96);
            auto& pbr = field(materials[id],"pbrMetallicRoughness");
            if (pbr.find("baseColorFactor") && !read(pbr,"baseColorFactor",part.baseColor,4)) return false;
            if (auto* binding=pbr.find("baseColorTexture")) {
                auto& textures=array(root_,"textures");
                auto index=number(*binding,"index");
                if (index>=textures.size() || number(*binding,"texCoord",0)!=0) return false;
                part.image=number(textures[index],"source");
                if (part.image>=array(root_,"images").size()) return false;
            }
        }
        auto& joints = array(skin,"joints");
        if ((rigid==missing && joints.empty()) || joints.size()>256 || number(primitive,"mode",4)!=4) return false;
        if (rigid!=missing) part.joints.push_back({ids_[rigid],{}});
        if (skin.find("inverseBindMatrices") && (!stream(bind,number(skin,"inverseBindMatrices"),"MAT4") ||
            bind.count < joints.size())) return false;
        for (unsigned i=0;i<joints.size();++i) {
            unsigned node = index(joints[i]);
            if (node>=ids_.size()) return false;
            Animation::Matrix m;
            if (bind.data) m={bind.vector(i),bind.vector(i,4),bind.vector(i,8),bind.vector(i,12)};
            part.joints.push_back({ids_[node],m});
        }
        auto& attrs = field(primitive,"attributes");
        if (!stream(position,number(attrs,"POSITION"),"VEC3") || position.count>Data::maxVertices) return false;
        if (rigid==missing && (!stream(joint,number(attrs,"JOINTS_0"),"VEC4",false) || joint.count!=position.count ||
            joint.normalized || joint.bytes>2 ||
            !stream(weight,number(attrs,"WEIGHTS_0"),"VEC4",false) || weight.count!=position.count ||
            (weight.kind!=5126 && !weight.normalized))) return false;
        if (attrs.find("NORMAL") && (!stream(normal,number(attrs,"NORMAL"),"VEC3") || normal.count!=position.count))
            return false;
        if (attrs.find("TEXCOORD_0") && (!stream(uv,number(attrs,"TEXCOORD_0"),"VEC2",false) ||
            uv.count!=position.count)) return false;
        if (primitive.find("indices") && (!stream(indices,number(primitive,"indices"),"SCALAR",false) ||
            indices.kind==5126 || indices.normalized)) return false;
        if (!data_.reservePart(position.count,indices.data ? indices.count : position.count)) return false;
        for (unsigned i=0;i<position.count;++i) {
            Vec3 p=position.vector(i), n=normal.data ? normal.vector(i) : Vec3{0,0,1};
            part.vertices.push_back({p.x,p.y,p.z,n.x,n.y,n.z,uv.data ? uv.value(i) : 0,uv.data ? uv.value(i,1) : 0});
            auto& w=part.weights.emplace_back();
            if (rigid!=missing) {
                w.values[0]=1;
                continue;
            }
            for (unsigned j=0;j<4;++j) {
                auto bone = unsigned(joint.value(i,j));
                if (bone>=joints.size()) return false;
                w.joints[j]=std::uint8_t(bone);
                w.values[j]=weight.value(i,j);
            }
            if (!Data::normalize(w)) return false;
        }
        if (indices.data) {
            for (unsigned i=0;i<indices.count;++i) {
                float idx=indices.value(i);
                if (idx>=position.count) return false;
                part.indices.push_back(unsigned(idx));
            }
        } else for (unsigned i=0;i<position.count;++i) part.indices.push_back(i);
        return true;
    }
  public:
    static Result<Data> read(std::string_view file, const Path& directory = {}, unsigned fps = 30,
                             bool textures=false) {
        if (!fps || fps>240 || file.size()>Data::byteBudget) return fail("Invalid glTF size or frame rate");
        std::string_view binary;
        if (file.starts_with("glTF")) {
            if (file.size()<20 || word(file.data()+4)!=2 || word(file.data()+8)!=file.size() ||
                word(file.data()+16)!=0x4e4f534a) return fail("Invalid GLB header");
            auto size = word(file.data()+12);
            if (size>file.size()-20) return fail("Invalid GLB JSON size");
            auto tail=file.substr(20+size);
            if (!tail.empty()) {
                if (tail.size()<8 || word(tail.data()+4)!=0x004e4942 || word(tail.data())!=tail.size()-8)
                    return fail("Invalid GLB binary chunk");
                binary=tail.substr(8);
            }
            file=file.substr(20,size);
        }
        auto doc = Json::Codec{}.parse(file);
        if (!doc || text(field(*doc,"asset"),"version")!="2.0") return fail("Expected glTF 2.0");
        AnimationGLTF input;
        input.root_ = std::move(*doc);
        input.data_.asset.spatial = true;
        input.data_.asset.fps = fps;
        if (!input.buffers(binary,directory)) return fail("Invalid glTF buffer or external path");
        if (!input.skeleton()) return fail("Invalid glTF node hierarchy or transform");
        if (!input.clips()) return fail("Unsupported glTF channel, accessor or key count");
        auto& skins = array(input.root_,"skins");
        auto& meshes = array(input.root_,"meshes");
        input.data_.staticMesh=input.data_.asset.clips.empty();
        auto& nodes = array(input.root_,"nodes");
        for (unsigned i=0;i<nodes.size();++i) {
            auto& node = nodes[i];
            if (!node.find("mesh") && !node.find("skin")) continue;
            bool skinned=node.find("skin")!=nullptr;
            if (skinned) input.data_.staticMesh=false;
            auto skin=number(node,"skin"), meshId=number(node,"mesh");
            if ((skinned && skin>=skins.size()) || meshId>=meshes.size()) return fail("Invalid glTF skin reference");
            auto& primitives = array(meshes[meshId],"primitives");
            if (primitives.empty()) return fail("Empty glTF skin");
            for (const auto& primitive : primitives)
                if (!input.mesh(skinned ? skins[skin] : field(node,"skin"),primitive,skinned ? missing : i))
                    return fail("Expected a triangular glTF mesh and valid attributes");
        }
        if (textures) {
            auto loaded=input.data_.loadTextures([&](unsigned id,std::size_t limit){
                return input.image(directory,id,limit);
            });
            if (!loaded) return fail(loaded.error());
        }
        return std::move(input.data_).finish();
    }
};
}
