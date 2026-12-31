#pragma once

#include <Alpha/Engine/Authoring/LevelFormat.hpp>
#include <Alpha/Engine/LightingFields.hpp>
#include <string_view>
#include <vector>

namespace Alpha::Engine::Authoring {

// Adapter for document properties. Rendering and baking share the same validated
// sources, transforms and material parameters, without constructing a game world.
class SceneLighting {
    std::vector<Surface3D> surfaces_;
    bool hasStatic_{};

    static bool read(const auto& component, auto& value) {
        bool valid = true;
        lightFields(value,[&](std::string_view key, auto& member) {
            for (const auto& field : component.fields)
                if (field.name == key && (field.text || !Levels::assign(member,field.value))) valid = false;
        });
        return valid && value.valid();
    }
    static bool eligible(const auto& object) {
        return object.spatial() && object.renderable() &&
            std::ranges::none_of(object.components,[&](const auto& c) {
                return c.type=="SkinnedMeshRenderer" || c.type=="PlayerInput" || c.type=="CharacterController3D" ||
                       c.type=="CharacterMotor" ||
                       c.type=="Spin" || c.type=="Velocity" || c.type=="Animator" ||
                       (c.type=="RigidBody3D" && !object.bits("RigidBody3D","fixed",0));
            });
    }
    static void write(auto& object, Surface3D value, bool clear) {
        auto& parts = object.components;
        auto part = std::ranges::find_if(parts,[](auto& p){ return p.type=="Surface3D"; });
        if (part==parts.end()) {
            if (clear) return;
            parts.push_back({"Surface3D",{{"alphaCutoff",0}}});
            part=std::prev(parts.end());
        }
        auto& fields=part->fields;
        lightFields(value,[&](std::string_view key, auto& member) {
            if (!key.starts_with("bake")) return;
            auto it=std::ranges::find_if(fields,[&](auto& f){ return f.name==key; });
            if (clear) {
                if (it!=fields.end()) fields.erase(it);
            } else if (it!=fields.end()) {
                it->value=double(member);
                it->text.reset();
            } else fields.push_back({std::string(key),double(member)});
        });
        const bool generated=fields.size()==1 && fields.front().name=="alphaCutoff" &&
                             !fields.front().text && fields.front().value==0;
        if (clear && (fields.empty() || generated) && part->material.empty()) parts.erase(part);
    }
public:
    Lighting3D lights;
    Surface3D surface(unsigned i) const { return i<surfaces_.size()?surfaces_[i]:Surface3D{}; }

    Status prepare(const auto& objects, unsigned mask=~0u, bool baking=false) {
        lights.clear();
        surfaces_.clear();
        hasStatic_=false;
        for (unsigned i=0;i<objects.size();++i) {
            const auto& obj=objects[i];
            if (!obj.spatial() || !(obj.renderMask()&mask)) continue;
            for (const auto& component:obj.components) {
                if (component.type=="Light3D") {
                    Light3D light;
                    if (!read(component,light) || !lights.add(obj.placement().transform(),light))
                        return fail("Invalid Light3D on "+obj.name);
                    hasStatic_|=light.baked;
                } else if (component.type=="ReflectionProbe3D") {
                    ReflectionProbe3D probe;
                    if (!read(component,probe) || !lights.add(obj.placement().transform(),probe))
                        return fail("Invalid ReflectionProbe3D on "+obj.name);
                } else if (component.type=="Surface3D") {
                    if (surfaces_.empty()) surfaces_.resize(objects.size());
                    if (!read(component,surfaces_[i])) return fail("Invalid Surface3D on "+obj.name);
                }
            }
        }
        if (lights.castsShadows()) for (unsigned i=0;i<objects.size();++i) {
            const auto& obj=objects[i];
            if (obj.spatial() && obj.renderable() && (obj.renderMask()&mask) && surface(i).castShadows &&
                (!baking || eligible(obj)) && !lights.occluder(i+1,obj.placement().transform()))
                return fail("Invalid shadow caster on "+obj.name);
        }
        lights.prepareShadows();
        return {};
    }

    Status bake(auto& objects, bool clear=false) {
        if (!clear) {
            if (auto status=prepare(objects,~0u,true); !status) return status;
            if (!hasStatic_) return fail("Set baked on at least one Light3D first");
        }
        for (unsigned i=0;i<objects.size();++i) {
            auto& obj=objects[i];
            if (clear || !eligible(obj) || !obj.renderMask()) {
                if (obj.bits("Surface3D","baked",0)) write(obj,{},true);
            } else {
                auto value=surface(i);
                lights.bake(i+1,obj.placement().transform(),value);
                write(obj,value,false);
            }
        }
        if (!clear) return prepare(objects);
        lights.clear();
        surfaces_.clear();
        hasStatic_ = false;
        return {};
    }
};
}
