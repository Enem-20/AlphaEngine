#pragma once
#include <Alpha/Engine/AnimationMotion.hpp>

namespace Alpha::Engine::Animation {
struct GroundPlane {
    float height{}, slopeX{}, slopeZ{};
    bool operator()(Vec3 p, float, float& y) const {
        y = height + p.x*slopeX + p.z*slopeZ;
        return std::isfinite(y);
    }
};

// Operate in model space. Only the surface query and particle integration are
// world-space so translating a character never moves the floor along with it.
inline bool placeFeet(const auto& rig, std::span<Pose> pose, const Matrix& world,
                      std::span<const float> inputs, auto&& ground) {
    for (const auto& foot : rig.feet) {
        if (foot.bone>=rig.bones.size() || !foot.chain || !(foot.reach>0)) return false;
        float w = influence(foot.weight,foot.input,inputs);
        if (!(w>=0 && w<=1)) return false;
        if (!w) continue;
        auto sole = world.point(pose[foot.bone].world.point({rig.bones[foot.bone].length,0,0}));
        float height;
        if (!ground(sole,foot.reach,height)) continue;
        float gap = height + foot.clearance - sole.y;
        if (!std::isfinite(gap)) return false;
        // Leave a raised foot in flight. Fade the correction out towards the
        // edge of the probe instead of snapping to another floor.
        float fade = std::clamp((1-std::abs(gap)/foot.reach)*4,0.f,1.f);
        if (!fade || std::abs(gap)<.0001f) continue;
        sole.y += gap*w*fade;
        IK ik{foot.bone,foot.chain,8};
        if (!world.local(sole,ik.goal) || !ik.solve(rig,pose)) return false;
    }
    return true;
}

namespace dynamics {
struct Contact {
    float floor{};
    bool hit{};
    Contact(Vec3 p,float reach,float radius,auto& ground) {
        hit=ground(p,reach,floor);
        floor+=radius;
    }
};
struct Particle {
    Vec3 position{}, velocity{};
    void advance(Vec3 target, const Body& b, float h, const Contact& contact) {
        using namespace motion;
        const float soften=1/(1+h*b.damping+h*h*b.stiffness);
        auto accel=scale(sub(target,position),b.stiffness);
        accel.y-=9.81f;
        velocity=scale(sub(velocity,scale(accel,-h)),soften);
        position=sub(position,scale(velocity,-h));
        if (contact.hit && position.y<contact.floor) {
            position.y=contact.floor;
            if (velocity.y<0) velocity.y=0;
            velocity.x/=1+8*h;
            velocity.z/=1+8*h;
        }
    }
};
}

// One particle at each configured tip. Parent-first, fixed-length constraints
// preserve the skin hierarchy. A configured skeleton root can translate freely.
struct BodyState {
    dynamics::Particle end{}, origin{};
    bool started{};
    void impulse(Vec3 delta) {
        end.velocity = motion::sub(end.velocity,motion::scale(delta,-1));
        origin.velocity = motion::sub(origin.velocity,motion::scale(delta,-1));
    }
    bool advance(const auto& rig, Pose& joint, const Matrix& base, const Matrix& world, const Body& b,
                 float weight, float dt, auto& ground) {
        using namespace motion;
        if (!(weight>=0 && weight<=1) || b.bone>=rig.bones.size()) return false;
        if (!weight) { started=false; return true; }
        const auto& bone=rig.bones[b.bone];
        Vec3 pivot=world.point(joint.world.origin);
        Vec3 target=world.point(joint.world.point({bone.length,0,0}));
        auto axis=sub(target,pivot);
        float length=std::sqrt(dot(axis,axis));
        if (!(length>1.e-6f)) return false;
        if (!started) {
            origin={pivot};
            end={target};
            started=true;
        }
        const float step=std::min(dt,.06666667f);
        const auto steps=1u+unsigned(step*59.99f);
        // A geometry sweep is more expensive than the integration itself.
        // Reuse the support height for every substep of this particle.
        dynamics::Contact contact(end.position,b.radius+length,b.radius,ground);
        if (bone.parent<0) {
            dynamics::Contact anchor(origin.position,b.radius+length,b.radius,ground);
            for (unsigned i=0; i<steps && step>0; ++i) origin.advance(pivot,b,step/steps,anchor);
        } else origin.position=pivot;
        for (unsigned i=0; i<steps && step>0; ++i) {
            float h=step/steps;
            end.advance(target,b,h,contact);
            auto edge=sub(end.position,origin.position);
            auto direction=unit(dot(edge,edge)>1.e-10f ? edge : axis);
            // Resolve floor contact and length together, avoiding a hidden
            // energy source from projecting a vertical bone back underground.
            if (contact.hit && origin.position.y+direction.y*length<contact.floor) {
                float y=std::clamp((contact.floor-origin.position.y)/length,-1.f,1.f);
                Vec3 flat=unit({direction.x,0,direction.z});
                if (!dot(flat,flat)) flat={1,0,0};
                direction=scale(flat,std::sqrt(1-y*y));
                direction.y=y;
            }
            end.position=sub(origin.position,scale(direction,-length));
            auto relative=sub(end.velocity,origin.velocity);
            end.velocity=sub(end.velocity,scale(direction,dot(direction,relative)));
        }
        const auto authored=joint.local;
        if (bone.parent<0 && !world.local(origin.position,joint.local.position)) return false;
        Vec3 goal;
        if (!world.local(end.position,goal) || !base.local(goal,goal)) return false;
        auto desired=sub(goal,joint.local.position);
        auto direction=Matrix::from(joint.local).x;
        if (!rig.spatial) direction.z=desired.z=0;
        aim(joint.local,direction,desired,rig.spatial);
        if (weight<1) joint.local=interpolate(authored,joint.local,weight);
        joint.world=base.child(Matrix::from(joint.local));
        return true;
    }
};

inline bool physicalPose(const auto& rig, std::span<Pose> pose, const Matrix& world,
                         std::span<const float> inputs, float dt, std::span<BodyState> states,
                         auto&& ground) {
    if (pose.size()<rig.bones.size() || states.size()<rig.bodies.size() ||
        !(dt>=0 && std::isfinite(dt)) || !placeFeet(rig,pose,world,inputs,ground)) return false;
    if (rig.bodies.empty()) return true;
    // Only recompose descendants after a simulated parent was visited. This
    // remains one pass even when the entire character becomes a ragdoll.
    unsigned next=0;
    const Matrix root;
    for (unsigned i=rig.bodies.front().bone; i<rig.bones.size(); ++i) {
        auto parent=rig.bones[i].parent;
        if (parent < -1 || parent>=int(i)) return false;
        const auto& base=parent<0 ? root : pose[parent].world;
        if (next) pose[i].world=base.child(Matrix::from(pose[i].local));
        if (next>=rig.bodies.size() || rig.bodies[next].bone!=i) continue;
        const auto& b=rig.bodies[next];
        if (!states[next].advance(rig,pose[i],base,world,b,influence(b.weight,b.input,inputs),dt,ground)) return false;
        ++next;
    }
    return next==rig.bodies.size();
}
}
