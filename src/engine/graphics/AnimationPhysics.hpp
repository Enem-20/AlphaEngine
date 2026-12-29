#pragma once
#include <Alpha/Engine/AnimationMotion.hpp>

namespace Alpha::Engine::Animation {
// The unlinked path carries no per-actor blend state or velocity parameters.
struct RigWeights {
    static constexpr float feet = 1, bodies = 1;
    static constexpr Vec3 velocity{};
};
struct PhysicalBlend {
    float feet{1}, bodies{1};
    Vec3 velocity{};
};

struct GroundPlane {
    float height{}, slopeX{}, slopeZ{};
    bool operator()(Vec3 p, float, float& y) const {
        y = height + p.x*slopeX + p.z*slopeZ;
        return std::isfinite(y);
    }
};

// Operate in model space. Only the surface query and particle integration are
// world-space so translating a character never moves the floor along with it.
template<class Blend = RigWeights>
inline bool placeFeet(const auto& rig, std::span<Pose> pose, const Matrix& world,
                      std::span<const float> inputs, auto&& ground, Blend blend = {}) {
    for (const auto& foot : rig.feet) {
        if (foot.bone>=rig.bones.size() || !foot.chain || !(foot.reach>0)) return false;
        float w = blend.feet * influence(foot.weight,foot.input,inputs);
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
// A transient bridge between model-space skeletons and world-space rigid
// bodies. The clip sample is scratch once the authored pose is complete.
class RagdollPose {
    std::span<Pose> joints_;
    Matrix world_;
    float weight_;

    static Matrix orientation(const Matrix& frame) {
        return {motion::unit(frame.x),motion::unit(frame.y),motion::unit(frame.z),frame.origin};
    }
public:
    RagdollPose(std::span<Pose> joints, const Transform& world, float weight)
        : joints_(joints), world_(Matrix::from(world)), weight_(weight) {
        for (auto& joint : joints_) joint.sample.scale.x = 0;
    }
    bool map(unsigned index, Transform& body, Vec3 anchor) {
        if (index >= joints_.size() || joints_[index].sample.scale.x) return false;
        auto& joint = joints_[index];
        joint.sample.scale.x = 1;
        if (weight_ > 0) joint.sample.rotation = body.rotation;
        else {
            const auto frame = orientation(world_.child(joint.world));
            body.rotation = motion::euler(frame);
            body.position = frame.point(motion::scale(anchor,-1));
        }
        return true;
    }
    // Preserve authored lengths and scales, including unmapped joints between
    // two bodies. Convert each rotation against its already blended parent.
    void apply(const auto& rig) {
        if (!weight_) return;
        const Matrix root;
        for (unsigned i=0; i<joints_.size(); ++i) {
            auto& joint = joints_[i];
            const int parent = rig.bones[i].parent;
            const auto& base = parent < 0 ? root : joints_[parent].world;
            if (joint.sample.scale.x) {
                const auto frame = orientation(world_.child(base));
                auto local = [&](Vec3 axis) {
                    return Vec3{motion::dot(frame.x,axis),motion::dot(frame.y,axis),motion::dot(frame.z,axis)};
                };
                const auto body = Matrix::from({{},joint.sample.rotation});
                auto desired = joint.local;
                desired.rotation = motion::euler({local(body.x),local(body.y),local(body.z)});
                joint.local = interpolate(joint.local,desired,weight_);
            }
            joint.world = base.child(Matrix::from(joint.local));
        }
    }
};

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
    template<class Blend = RigWeights>
    bool advance(const auto& rig, Pose& joint, const Matrix& base, const Matrix& world, const Body& b,
                 float weight, float dt, auto& ground, Blend blend = {}) {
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
            origin={pivot,blend.velocity};
            end={target,blend.velocity};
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

template<class Blend = RigWeights>
inline bool physicalPose(const auto& rig, std::span<Pose> pose, const Matrix& world,
                         std::span<const float> inputs, float dt, std::span<BodyState> states,
                         auto&& ground, Blend blend = {}) {
    if (pose.size()<rig.bones.size() || states.size()<rig.bodies.size() ||
        !(dt>=0 && std::isfinite(dt)) || !placeFeet(rig,pose,world,inputs,ground,blend)) return false;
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
        float weight=influence(b.weight,b.input,inputs);
        if (b.input<0) weight*=blend.bodies;
        if (!states[next].advance(rig,pose[i],base,world,b,weight,dt,ground,blend)) return false;
        ++next;
    }
    return next==rig.bodies.size();
}
}
