#include "jolt_shim.h"

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <mutex>
#include <thread>
#include <tuple>
#include <vector>

using namespace JPH;

namespace {

constexpr uint32_t CMD_IMPULSE  = 1u;
constexpr uint32_t CMD_TORQUE   = 2u;
constexpr uint32_t CMD_SET_VEL  = 4u;
constexpr uint32_t CMD_TELEPORT = 8u;
constexpr uint32_t CMD_SET_SPIN = 16u;

constexpr uint kMaxBodies = 2048;
constexpr uint kMaxContacts = 4096;

namespace Layers {
    static constexpr ObjectLayer NON_MOVING = 0;
    static constexpr ObjectLayer MOVING = 1;
    static constexpr ObjectLayer NUM_LAYERS = 2;
}

namespace BroadPhaseLayers {
    static constexpr BroadPhaseLayer NON_MOVING(0);
    static constexpr BroadPhaseLayer MOVING(1);
    static constexpr uint NUM_LAYERS(2);
}

class ObjectLayerPairFilterImpl final : public ObjectLayerPairFilter {
public:
    bool ShouldCollide(ObjectLayer a, ObjectLayer b) const override {
        switch (a) {
            case Layers::NON_MOVING: return b == Layers::MOVING;
            case Layers::MOVING:     return true;
            default:                 return false;
        }
    }
};

class BPLayerInterfaceImpl final : public BroadPhaseLayerInterface {
public:
    BPLayerInterfaceImpl() {
        mMap[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
        mMap[Layers::MOVING]     = BroadPhaseLayers::MOVING;
    }
    uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::NUM_LAYERS; }
    BroadPhaseLayer GetBroadPhaseLayer(ObjectLayer layer) const override { return mMap[layer]; }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char *GetBroadPhaseLayerName(BroadPhaseLayer layer) const override {
        return layer == BroadPhaseLayers::NON_MOVING ? "NON_MOVING" : "MOVING";
    }
#endif
private:
    BroadPhaseLayer mMap[Layers::NUM_LAYERS];
};

class ObjectVsBroadPhaseLayerFilterImpl final : public ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(ObjectLayer a, BroadPhaseLayer b) const override {
        switch (a) {
            case Layers::NON_MOVING: return b == BroadPhaseLayers::MOVING;
            case Layers::MOVING:     return true;
            default:                 return false;
        }
    }
};

struct BodyContacts {
    uint32_t count = 0;
    float peak_impulse = 0.0f;
};

// Records every contact of a step. Jolt calls it from its worker threads, in no fixed order. All memory is reserved
// up front, so a step does not allocate here.
class ContactRecorder final : public ContactListener {
public:
    ContactRecorder() : mBodies(kMaxBodies) { mContacts.reserve(kMaxContacts); }

    void Begin() {
        for (const SgContactObs &c : mContacts) {
            mBodies[BodyID(c.body_a).GetIndex()] = {};
            mBodies[BodyID(c.body_b).GetIndex()] = {};
        }
        mContacts.clear();
        mDropped = 0;
    }

    // Sorted, so that the same step reports the same list whatever the threads did.
    void End() {
        std::sort(mContacts.begin(), mContacts.end(), [](const SgContactObs &a, const SgContactObs &b) {
            return std::tie(a.body_a, a.body_b, a.px, a.py, a.pz) < std::tie(b.body_a, b.body_b, b.px, b.py, b.pz);
        });
        for (const SgContactObs &c : mContacts) {
            for (uint32_t raw : { c.body_a, c.body_b }) {
                BodyContacts &s = mBodies[BodyID(raw).GetIndex()];
                s.count += 1;
                s.peak_impulse = std::max(s.peak_impulse, c.impulse);
            }
        }
    }

    void OnContactAdded(const Body &b1, const Body &b2, const ContactManifold &manifold, ContactSettings &) override {
        Record(b1, b2, manifold);
    }

    void OnContactPersisted(const Body &b1, const Body &b2, const ContactManifold &manifold, ContactSettings &) override {
        Record(b1, b2, manifold);
    }

    const std::vector<SgContactObs> &Contacts() const { return mContacts; }
    BodyContacts Of(BodyID id) const { return mBodies[id.GetIndex()]; }
    uint32_t Dropped() const { return mDropped; }

private:
    // The impulse is an estimate: what it takes to stop the bodies' centres approaching along the normal.
    void Record(const Body &b1, const Body &b2, const ContactManifold &manifold) {
        Vec3 rel_v = b1.GetLinearVelocity() - b2.GetLinearVelocity();
        float approach = std::fabs(rel_v.Dot(manifold.mWorldSpaceNormal));
        float inv1 = b1.IsDynamic() ? b1.GetMotionProperties()->GetInverseMass() : 0.0f;
        float inv2 = b2.IsDynamic() ? b2.GetMotionProperties()->GetInverseMass() : 0.0f;
        float denom = inv1 + inv2;
        RVec3 p = manifold.GetWorldSpaceContactPointOn1(0);
        Vec3 n = manifold.mWorldSpaceNormal; // from b1 to b2
        SgContactObs c = {
            b1.GetID().GetIndexAndSequenceNumber(), b2.GetID().GetIndexAndSequenceNumber(),
            (float)p.GetX(), (float)p.GetY(), (float)p.GetZ(),
            n.GetX(), n.GetY(), n.GetZ(),
            denom > 1e-6f ? approach / denom : 0.0f,
        };
        std::lock_guard<std::mutex> lock(mMutex);
        if (mContacts.size() < kMaxContacts) mContacts.push_back(c);
        else mDropped += 1;
    }

    std::mutex mMutex;
    std::vector<SgContactObs> mContacts;
    std::vector<BodyContacts> mBodies; // by body index
    uint32_t mDropped = 0;
};

struct World {
    TempAllocatorImpl temp_allocator;
    JobSystemThreadPool job_system;
    BPLayerInterfaceImpl bp_interface;
    ObjectVsBroadPhaseLayerFilterImpl obj_vs_bp;
    ObjectLayerPairFilterImpl obj_vs_obj;
    ContactRecorder contacts;
    PhysicsSystem physics;
    bool statics_added = false; // since the last step
    uint32_t step_errors = 0, rejected_bodies = 0, rejected_cmds = 0, last_reject = SG_REJECT_NONE;

    World()
        : temp_allocator(10 * 1024 * 1024),
          job_system(cMaxPhysicsJobs, cMaxPhysicsBarriers,
                     std::max(1, (int)std::thread::hardware_concurrency() - 1)) {
        const uint cBodyMutexes = 0; // Jolt's default
        const uint cMaxBodyPairs = 4096;
        physics.Init(kMaxBodies, cBodyMutexes, cMaxBodyPairs, kMaxContacts, bp_interface, obj_vs_bp, obj_vs_obj);
        physics.SetGravity(Vec3(0.0f, -9.81f, 0.0f));
        physics.SetContactListener(&contacts);
    }
};

std::mutex gInitMutex;
int gRefCount = 0;

void EnsureJoltInit() {
    std::lock_guard<std::mutex> lock(gInitMutex);
    if (gRefCount == 0) {
        RegisterDefaultAllocator();
        Factory::sInstance = new Factory();
        RegisterTypes();
    }
    gRefCount += 1;
}

void ReleaseJoltInit() {
    std::lock_guard<std::mutex> lock(gInitMutex);
    gRefCount -= 1;
    if (gRefCount == 0) {
        UnregisterTypes();
        delete Factory::sInstance;
        Factory::sInstance = nullptr;
    }
}

World &world_of(uint64_t world) { return *reinterpret_cast<World *>(world); }

bool finite3(float x, float y, float z) { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z); }

struct BoxDesc {
    float pos[3], half[3];
    float mass; // 0: static
    float friction, restitution;
    EAllowedDOFs dofs;
};

uint32_t reject_body(World &w, uint32_t why) {
    w.rejected_bodies += 1;
    w.last_reject = why;
    return 0;
}

uint32_t add_box(World &w, const BoxDesc &d) {
    const bool moving = d.dofs != EAllowedDOFs::None;
    if (!finite3(d.pos[0], d.pos[1], d.pos[2]) || !finite3(d.half[0], d.half[1], d.half[2])
        || !finite3(d.mass, d.friction, d.restitution))
        return reject_body(w, SG_REJECT_NOT_FINITE);
    const float thinnest = std::min({ d.half[0], d.half[1], d.half[2] });
    if (thinnest <= 0.0f) return reject_body(w, SG_REJECT_SIZE);
    if (moving && d.mass <= 0.0f) return reject_body(w, SG_REJECT_MASS);

    // Jolt refuses a box thinner than its rounded edge.
    BoxShapeSettings shape(Vec3(d.half[0], d.half[1], d.half[2]), std::min(cDefaultConvexRadius, thinnest));
    ShapeSettings::ShapeResult made = shape.Create();
    if (made.HasError()) return reject_body(w, SG_REJECT_SIZE);
    BodyCreationSettings settings(
        made.Get(), RVec3(d.pos[0], d.pos[1], d.pos[2]), Quat::sIdentity(),
        moving ? EMotionType::Dynamic : EMotionType::Static, moving ? Layers::MOVING : Layers::NON_MOVING);
    settings.mFriction = d.friction;
    settings.mRestitution = d.restitution;
    if (moving) {
        settings.mOverrideMassProperties = EOverrideMassProperties::CalculateInertia;
        settings.mMassPropertiesOverride.mMass = d.mass;
        settings.mLinearDamping = 0.08f;
        settings.mAngularDamping = 0.25f;
        settings.mAllowedDOFs = d.dofs;
    }
    BodyID id = w.physics.GetBodyInterface().CreateAndAddBody(settings, moving ? EActivation::Activate : EActivation::DontActivate);
    if (id.IsInvalid()) return reject_body(w, SG_REJECT_FULL);
    w.statics_added |= !moving;
    return id.GetIndexAndSequenceNumber();
}

} // namespace

extern "C" {

void sausage_jolt_layout(uint32_t *out, size_t out_count) {
    const uint32_t sizes[] = { sizeof(SgBodyObs), sizeof(SgContactObs), sizeof(SgBodyCmd), sizeof(SgWorldStats) };
    for (size_t i = 0; i < out_count && i < std::size(sizes); ++i) out[i] = sizes[i];
}

uint64_t sausage_jolt_create(void) {
    EnsureJoltInit();
    auto *w = new World();
    return reinterpret_cast<uint64_t>(w);
}

void sausage_jolt_destroy(uint64_t world) {
    if (!world) return;
    delete reinterpret_cast<World *>(world);
    ReleaseJoltInit();
}

uint32_t sausage_jolt_add_static_box(
    uint64_t world, float px, float py, float pz, float hx, float hy, float hz, float friction) {
    return add_box(world_of(world), { { px, py, pz }, { hx, hy, hz }, 0.0f, friction, 0.0f, EAllowedDOFs::None });
}

uint32_t sausage_jolt_add_dynamic_box(
    uint64_t world, float px, float py, float pz, float hx, float hy, float hz,
    float mass, float friction, float restitution) {
    return add_box(world_of(world), { { px, py, pz }, { hx, hy, hz }, mass, friction, restitution, EAllowedDOFs::All });
}

uint32_t sausage_jolt_add_upright_box(
    uint64_t world, float px, float py, float pz, float hx, float hy, float hz, float mass, float friction) {
    const EAllowedDOFs slide = EAllowedDOFs::TranslationX | EAllowedDOFs::TranslationY | EAllowedDOFs::TranslationZ;
    return add_box(world_of(world), { { px, py, pz }, { hx, hy, hz }, mass, friction, 0.0f, slide });
}

void sausage_jolt_step(uint64_t world, float dt) {
    World &w = world_of(world);
    if (w.statics_added) {
        w.physics.OptimizeBroadPhase();
        w.statics_added = false;
    }
    w.contacts.Begin();
    w.step_errors |= (uint32_t)w.physics.Update(dt, 1, &w.temp_allocator, &w.job_system);
    w.contacts.End();
}

uint32_t sausage_jolt_capture(
    uint64_t world,
    const uint32_t *ids, size_t id_count,
    SgBodyObs *out, size_t out_count) {
    auto *w = reinterpret_cast<World *>(world);
    const BodyLockInterface &bli = w->physics.GetBodyLockInterfaceNoLock();
    size_t n = std::min(id_count, out_count);
    for (size_t i = 0; i < n; ++i) {
        uint32_t raw = ids[i];
        SgBodyObs &dst = out[i];
        std::memset(&dst, 0, sizeof(dst));
        dst.id = raw;
        dst.rot_w = 1.0f;
        if (raw == 0) continue;

        BodyID bid(raw);
        BodyLockRead lock(bli, bid);
        if (!lock.Succeeded()) continue;
        const Body &body = lock.GetBody();
        RVec3 p = body.GetCenterOfMassPosition();
        Quat q = body.GetRotation();
        Vec3 v = body.GetLinearVelocity();
        Vec3 av = body.GetAngularVelocity();
        dst.pos_x = (float)p.GetX();
        dst.pos_y = (float)p.GetY();
        dst.pos_z = (float)p.GetZ();
        dst.rot_x = q.GetX();
        dst.rot_y = q.GetY();
        dst.rot_z = q.GetZ();
        dst.rot_w = q.GetW();
        dst.vel_x = v.GetX();
        dst.vel_y = v.GetY();
        dst.vel_z = v.GetZ();
        dst.spin_x = av.GetX();
        dst.spin_y = av.GetY();
        dst.spin_z = av.GetZ();
        dst.inv_mass = body.IsDynamic() ? body.GetMotionProperties()->GetInverseMass() : 0.0f;
        BodyContacts cs = w->contacts.Of(bid);
        dst.contact_count = cs.count;
        dst.peak_impulse = cs.peak_impulse;
        dst.sleeping = body.IsActive() ? 0u : 1u;
    }
    return (uint32_t)n;
}

uint32_t sausage_jolt_capture_contacts(uint64_t world, SgContactObs *out, size_t out_count) {
    const std::vector<SgContactObs> &contacts = world_of(world).contacts.Contacts();
    size_t n = std::min(contacts.size(), out_count);
    std::copy_n(contacts.begin(), n, out);
    return (uint32_t)n;
}

void sausage_jolt_flush(uint64_t world, const SgBodyCmd *cmds, size_t cmd_count) {
    World &w = world_of(world);
    BodyInterface &bi = w.physics.GetBodyInterface();
    for (size_t i = 0; i < cmd_count; ++i) {
        const SgBodyCmd &c = cmds[i];
        if (c.id == 0) continue;
        BodyID bid(c.id);
        // One bad number would spread through every body it touches.
        const bool finite = finite3(c.ix, c.iy, c.iz) && finite3(c.tx, c.ty, c.tz);
        if (!finite || !bi.IsAdded(bid)) {
            w.rejected_cmds += 1;
            w.last_reject = finite ? SG_REJECT_UNKNOWN_BODY : SG_REJECT_NOT_FINITE;
            continue;
        }
        Vec3 linear(c.ix, c.iy, c.iz), angular(c.tx, c.ty, c.tz);
        if (c.flags & CMD_TELEPORT) {
            bi.SetPositionAndRotation(bid, RVec3(linear), Quat::sIdentity(), EActivation::Activate);
            bi.SetLinearAndAngularVelocity(bid, Vec3::sZero(), Vec3::sZero());
            continue;
        }
        if (c.flags & CMD_SET_VEL) bi.SetLinearVelocity(bid, linear);
        if (c.flags & CMD_SET_SPIN) bi.SetAngularVelocity(bid, angular);
        if (c.flags & CMD_IMPULSE) bi.AddImpulse(bid, linear);
        if (c.flags & CMD_TORQUE) bi.AddAngularImpulse(bid, angular);
    }
}

uint32_t sausage_jolt_overlap_sphere(
    uint64_t world,
    float cx, float cy, float cz,
    float radius,
    uint32_t exclude_id,
    uint32_t *out_ids, size_t out_cap) {
    auto *w = reinterpret_cast<World *>(world);
    SphereShape sphere(radius);
    AllHitCollisionCollector<CollideShapeCollector> collector;
    CollideShapeSettings settings;
    RMat44 xform = RMat44::sTranslation(RVec3(cx, cy, cz));
    w->physics.GetNarrowPhaseQuery().CollideShape(
        &sphere, Vec3::sReplicate(1.0f), xform, settings, RVec3::sZero(), collector);

    uint32_t written = 0;
    for (const CollideShapeResult &hit : collector.mHits) {
        uint32_t bid = hit.mBodyID2.GetIndexAndSequenceNumber();
        if (bid == exclude_id) continue;
        bool dup = false;
        for (uint32_t k = 0; k < written; ++k) {
            if (out_ids[k] == bid) { dup = true; break; }
        }
        if (dup) continue;
        if (written < out_cap) {
            out_ids[written++] = bid;
        }
    }
    return written;
}

void sausage_jolt_stats(uint64_t world, SgWorldStats *out, size_t out_count) {
    if (out_count == 0) return;
    const World &w = world_of(world);
    *out = {
        w.physics.GetNumBodies(), w.physics.GetNumActiveBodies(EBodyType::RigidBody), w.physics.GetMaxBodies(),
        (uint32_t)w.contacts.Contacts().size(), w.contacts.Dropped(), w.step_errors,
        w.rejected_bodies, w.rejected_cmds, w.last_reject,
    };
}

} // extern "C"
