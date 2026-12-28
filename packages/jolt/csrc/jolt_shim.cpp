#include "jolt_shim.h"
#include "colliders.h"

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/StateRecorder.h>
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
constexpr uint32_t CMD_WAKE     = 32u;
constexpr uint32_t CMD_SLEEP    = 64u;
constexpr uint32_t CMD_MOVE_KINEMATIC = 128u;

constexpr uint kMaxBodies = 2048;
constexpr uint kMaxJoints = 4096;
constexpr uint kMaxColliders = 256;
constexpr size_t kMostRetired = 256u << 20; // bytes of colliders that are gone, kept for light snapshots
constexpr uint kMaxContacts = 8192;
constexpr uint kMaxOverlaps = 16384; // before the doubles are taken out
constexpr uint kMaxBodyPairs = 16384;
constexpr uint32_t kMaxParts = 64; // of one body
constexpr uint32_t kNone = ~0u;
constexpr float kMost = 1.0e9f; // no number may be larger; as a limit, it is none

namespace BroadPhaseLayers {
    static constexpr BroadPhaseLayer NON_MOVING(0);
    static constexpr BroadPhaseLayer MOVING(1);
    static constexpr uint NUM_LAYERS(2);
}

// A set of pairs of bodies, by index. Broad phase threads read it for every pair they find.
class PairTable {
public:
    PairTable() : mBits(kMaxBodies * kMaxBodies / 64), mCount(kMaxBodies) {}

    bool Has(uint32_t a, uint32_t b) const { return mBits[(a * kMaxBodies + b) / 64] >> (b % 64) & 1; }

    // Whether that changed anything.
    bool Set(uint32_t a, uint32_t b, bool on) {
        if (Has(a, b) == on) return false;
        for (int n = 0; n < 2; ++n, std::swap(a, b)) {
            mBits[(a * kMaxBodies + b) / 64] ^= uint64_t(1) << (b % 64);
            mCount[a] += on ? 1 : -1;
        }
        return true;
    }

    // Calls `f` with each partner of `a`, lowest first. `f` may take that pair out.
    template <class F> void Each(uint32_t a, F f) const {
        if (mCount[a] == 0) return;
        for (uint32_t word = 0; word < kMaxBodies / 64; ++word)
            for (uint64_t bits = mBits[a * (kMaxBodies / 64) + word]; bits; bits &= bits - 1)
                f(word * 64 + CountTrailingZeros((uint32)bits ? (uint32)bits : (uint32)(bits >> 32)) + ((uint32)bits ? 0 : 32));
    }

    void Clear(uint32_t a) { Each(a, [&](uint32_t b) { Set(a, b, false); }); }

private:
    std::vector<uint64_t> mBits;
    std::vector<uint32_t> mCount;
};

// Who touches whom. Jolt knows each body by an "object layer" of its own, which is its index, so that every body can
// have its own mask and exceptions, and a change needs no word to Jolt.
struct Filter { uint32_t layer = 0, mask = 0, group = 0, fixed = 0; };

class Filters final : public ObjectLayerPairFilter, public ObjectVsBroadPhaseLayerFilter, public BroadPhaseLayerInterface {
public:
    Filter of[kMaxBodies];
    PairTable apart;  // told to
    PairTable joined; // by a joint that says so

    bool ShouldCollide(ObjectLayer a, ObjectLayer b) const override {
        const Filter &x = of[a], &y = of[b];
        return (x.layer & y.mask) && (y.layer & x.mask) && !(x.group && x.group == y.group) && !apart.Has(a, b) && !joined.Has(a, b);
    }
    bool ShouldCollide(ObjectLayer a, BroadPhaseLayer b) const override { return !of[a].fixed || b == BroadPhaseLayers::MOVING; }
    uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::NUM_LAYERS; }
    BroadPhaseLayer GetBroadPhaseLayer(ObjectLayer a) const override {
        return of[a].fixed ? BroadPhaseLayers::NON_MOVING : BroadPhaseLayers::MOVING;
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char *GetBroadPhaseLayerName(BroadPhaseLayer layer) const override {
        return layer == BroadPhaseLayers::NON_MOVING ? "NON_MOVING" : "MOVING";
    }
#endif
};

struct BodyContacts {
    uint32_t count = 0;
    float peak_impulse = 0.0f;
};

// Records every contact of a step, and apart from them what is inside sensors. Jolt calls it from its worker threads, in no fixed order. All memory is reserved
// up front, so a step does not allocate here.
class ContactRecorder final : public ContactListener {
public:
    ContactRecorder() : mBodies(kMaxBodies) {
        mTouches.reserve(kMaxContacts);
        mContacts.reserve(kMaxContacts);
        mOverlaps.reserve(kMaxOverlaps);
    }

    void Begin() {
        Uncount();
        mTouches.clear();
        mContacts.clear();
        mOverlaps.clear();
        mDropped = mDroppedOverlaps = 0;
    }

    // After a step: what the solver did in each contact, in place of the estimates.
    void Solved(const PhysicsSystem &physics) {
        if (!mTouches.empty()) {
            // The swept ones come after the others, so of two with one key the first is the one that was solved.
            std::stable_sort(mTouches.begin(), mTouches.end(), [](const Touch &a, const Touch &b) { return a.key < b.key; });
            SolvedImpulses solved(mTouches);
            physics.SaveState(solved, EStateRecorderState::Contacts);
        }
        for (const Touch &t : mTouches) mContacts.push_back(t.obs);
        End();
    }

    // Sorted, so that the same step reports the same list whatever the threads did. Two that tie are the same to the bit.
    void End() {
        std::sort(mContacts.begin(), mContacts.end(), Before);
        Count();
        // Bodies of several parts touch a sensor more than once.
        auto key = [](const SgOverlapPair &o) { return uint64_t(o.sensor) << 32 | o.other; };
        std::sort(mOverlaps.begin(), mOverlaps.end(), [key](const SgOverlapPair &a, const SgOverlapPair &b) { return key(a) < key(b); });
        mOverlaps.erase(std::unique(mOverlaps.begin(), mOverlaps.end(), [key](const SgOverlapPair &a, const SgOverlapPair &b) { return key(a) == key(b); }), mOverlaps.end());
    }

    void OnContactAdded(const Body &b1, const Body &b2, const ContactManifold &manifold, ContactSettings &) override {
        Record(b1, b2, manifold);
    }

    void OnContactPersisted(const Body &b1, const Body &b2, const ContactManifold &manifold, ContactSettings &) override {
        Record(b1, b2, manifold);
    }

    void Restore(const std::vector<SgContactObs> &contacts, uint32_t dropped, const std::vector<SgOverlapPair> &overlaps, uint32_t dropped_overlaps) {
        Begin();
        mContacts.assign(contacts.begin(), contacts.end());
        mOverlaps.assign(overlaps.begin(), overlaps.end());
        mDropped = dropped;
        mDroppedOverlaps = dropped_overlaps;
        End();
    }

    // Drops the contacts and overlaps of bodies that are gone, or no longer where they had them.
    template <class Gone> void Forget(Gone gone) {
        Uncount();
        mContacts.erase(std::remove_if(mContacts.begin(), mContacts.end(), [&](const SgContactObs &c) { return gone(c.body_a) || gone(c.body_b); }), mContacts.end());
        mOverlaps.erase(std::remove_if(mOverlaps.begin(), mOverlaps.end(), [&](const SgOverlapPair &o) { return gone(o.sensor) || gone(o.other); }), mOverlaps.end());
        Count();
    }

    const std::vector<SgContactObs> &Contacts() const { return mContacts; }
    BodyContacts Of(BodyID id) const { return mBodies[id.GetIndex()]; }
    uint32_t Dropped() const { return mDropped; }
    const std::vector<SgOverlapPair> &Overlaps() const { return mOverlaps; }
    uint32_t DroppedOverlaps() const { return mDroppedOverlaps; }

private:
    struct Touch {
        SubShapeIDPair key;
        SgContactObs obs;
    };

    // Jolt keeps what it solved with for the next step to begin from, and has no other way to ask for it than to save it.
    // This takes that apart as it is written: ContactConstraintManager::ManifoldCache::SaveState. The tests of
    // contact_tests.blood tell when a new Jolt writes something else.
    class SolvedImpulses final : public StateRecorder {
    public:
        explicit SolvedImpulses(std::vector<Touch> &touches) : mTouches(touches) {}

        void WriteBytes(const void *data, size_t size) override {
            const uint8_t *from = static_cast<const uint8_t *>(data);
            while (size > 0 && mNext != Done) {
                const size_t n = std::min(size, Size(mNext) - mHave);
                std::memcpy(mPart + mHave, from, n);
                mHave += n;
                from += n;
                size -= n;
                if (mHave == Size(mNext)) { mHave = 0; Take(); }
            }
        }
        void ReadBytes(void *data, size_t size) override { std::memset(data, 0, size); }
        bool IsEOF() const override { return false; }
        bool IsFailed() const override { return false; }

    private:
        enum Part { What, Pairs, Pair, Manifolds, Manifold, Point, Done };
        // key, points, normal, friction and its twist; the place on each body, impulse
        static constexpr size_t kManifoldBytes = 16 + 2 + 12 + 8 + 4, kPointBytes = 12 + 12 + 4;

        static size_t Size(Part p) {
            switch (p) {
            case What: return sizeof(EStateRecorderState);
            case Pairs: case Manifolds: return 4;
            case Pair: return 8 + 12 + 12; // the bodies, and how they lay to each other
            case Manifold: return kManifoldBytes;
            default: return kPointBytes;
            }
        }

        void Take() {
            switch (mNext) {
            case What: mNext = Pairs; break;
            case Pairs: std::memcpy(&mPairs, mPart, 4); NextPair(); break;
            case Pair: mNext = Manifolds; break;
            case Manifolds: std::memcpy(&mManifolds, mPart, 4); NextManifold(); break;
            case Manifold: {
                std::memcpy(&mKey, mPart, 16);
                uint16_t points;
                std::memcpy(&points, mPart + 16, 2);
                mPoints = points;
                std::memcpy(mFriction, mPart + 30, 8);
                mSum = 0.0f;
                NextPoint();
                break;
            }
            case Point: {
                float push;
                std::memcpy(&push, mPart + 24, 4);
                mSum += push;
                NextPoint();
                break;
            }
            case Done: break;
            }
        }
        void NextPair() { mNext = mPairs-- > 0 ? Pair : Done; }
        void NextManifold() { if (mManifolds-- > 0) mNext = Manifold; else NextPair(); }
        void NextPoint() {
            if (mPoints-- > 0) { mNext = Point; return; }
            auto t = std::lower_bound(mTouches.begin(), mTouches.end(), mKey, [](const Touch &a, const SubShapeIDPair &key) { return a.key < key; });
            if (t != mTouches.end() && t->key == mKey) {
                // The two ways friction works in, as ContactConstraintManager chooses them.
                const Vec3 n(t->obs.nx, t->obs.ny, t->obs.nz), along = n.GetNormalizedPerpendicular();
                const Vec3 f = along * mFriction[0] + n.Cross(along) * mFriction[1];
                t->obs.impulse = mSum;
                t->obs.fx = f.GetX();
                t->obs.fy = f.GetY();
                t->obs.fz = f.GetZ();
            }
            NextManifold();
        }

        std::vector<Touch> &mTouches; // by key
        Part mNext = What;
        uint8_t mPart[64];
        size_t mHave = 0;
        uint32_t mPairs = 0, mManifolds = 0, mPoints = 0;
        SubShapeIDPair mKey;
        float mFriction[2] = {}, mSum = 0.0f;
    };

    // By bodies and then by all numbers. The bits of a float, with the lower half of the numbers turned over, are in its order.
    static bool Before(const SgContactObs &a, const SgContactObs &b) {
        uint32_t x[sizeof(SgContactObs) / 4], y[sizeof(SgContactObs) / 4];
        std::memcpy(x, &a, sizeof x);
        std::memcpy(y, &b, sizeof y);
        for (size_t i = 2; i < std::size(x); ++i)
            for (uint32_t *n : { &x[i], &y[i] }) *n = *n >> 31 ? ~*n : *n | 0x80000000u;
        return std::lexicographical_compare(std::begin(x), std::end(x), std::begin(y), std::end(y));
    }

    void Uncount() {
        for (const SgContactObs &c : mContacts)
            for (uint32_t raw : { c.body_a, c.body_b }) mBodies[BodyID(raw).GetIndex()] = {};
    }
    void Count() {
        for (const SgContactObs &c : mContacts) {
            for (uint32_t raw : { c.body_a, c.body_b }) {
                BodyContacts &s = mBodies[BodyID(raw).GetIndex()];
                s.count += 1;
                s.peak_impulse = std::max(s.peak_impulse, c.impulse);
            }
        }
    }

    // The impulse is an estimate, which stays for swept contacts: what it takes to stop the bodies' centres approaching
    // along the normal. Solved puts the true one in for all others.
    void Record(const Body &b1, const Body &b2, const ContactManifold &manifold) {
        if (b1.IsSensor() || b2.IsSensor()) {
            const uint32_t id1 = b1.GetID().GetIndexAndSequenceNumber(), id2 = b2.GetID().GetIndexAndSequenceNumber();
            std::lock_guard<std::mutex> lock(mMutex);
            if (b1.IsSensor()) RecordOverlap({ id1, id2 });
            if (b2.IsSensor()) RecordOverlap({ id2, id1 });
            return;
        }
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
            denom > 1e-6f ? approach / denom : 0.0f, 0.0f, 0.0f, 0.0f,
        };
        std::lock_guard<std::mutex> lock(mMutex);
        if (mTouches.size() < kMaxContacts) mTouches.push_back({ SubShapeIDPair(b1.GetID(), manifold.mSubShapeID1, b2.GetID(), manifold.mSubShapeID2), c });
        else mDropped += 1;
    }

    void RecordOverlap(SgOverlapPair o) { // with the lock held
        if (mOverlaps.size() < kMaxOverlaps) mOverlaps.push_back(o);
        else mDroppedOverlaps += 1;
    }

    std::mutex mMutex;
    std::vector<Touch> mTouches; // of the step that runs
    std::vector<SgContactObs> mContacts;
    std::vector<BodyContacts> mBodies; // by body index
    std::vector<SgOverlapPair> mOverlaps;
    uint32_t mDropped = 0, mDroppedOverlaps = 0;
};

// Reads or writes a snapshot in memory.
class SnapshotStream final : public StateRecorder {
public:
    explicit SnapshotStream(std::vector<uint8_t> &out) : mOut(&out) {}
    SnapshotStream(const uint8_t *in, size_t size) : mIn(in), mSize(size) {}

    void WriteBytes(const void *data, size_t size) override {
        const uint8_t *bytes = static_cast<const uint8_t *>(data);
        mOut->insert(mOut->end(), bytes, bytes + size);
    }
    template <class T> void WriteAll(const std::vector<T> &v) { WriteBytes(v.data(), v.size() * sizeof(T)); }
    template <class T> void ReadAll(std::vector<T> &v, size_t count) {
        mFailed |= count > (mSize - mAt) / sizeof(T);
        v.resize(mFailed ? 0 : count);
        ReadBytes(v.data(), v.size() * sizeof(T));
    }
    void ReadBytes(void *data, size_t size) override {
        mFailed |= size > mSize - mAt;
        if (mFailed) { std::memset(data, 0, size); return; }
        std::memcpy(data, mIn + mAt, size);
        mAt += size;
    }
    void Skip(size_t size) {
        mFailed |= size > mSize - mAt;
        if (!mFailed) mAt += size;
    }
    // As a file has it: only once something was read past the end.
    bool IsEOF() const override { return mFailed; }
    bool IsFailed() const override { return mFailed; }

private:
    std::vector<uint8_t> *mOut = nullptr;
    const uint8_t *mIn = nullptr;
    size_t mSize = 0, mAt = 0;
    bool mFailed = false;
};

// Numbers for bodies, and for joints. A number comes back only when all others had their turn, and then as another id, so
// that an old id does not name something new.
struct Slots {
    static constexpr uint32_t kLive = 256;

    explicit Slots(uint32_t limit) : max(limit) { state.reserve(limit); }

    uint32_t Next() const { // or `max` when all are taken
        if (state.size() < max) return (uint32_t)state.size();
        for (uint32_t i = 0; i < max && live < max; ++i)
            if (!Live((cursor + i) % max)) return (cursor + i) % max;
        return max;
    }
    uint32_t Take(uint32_t i) {
        if (i == state.size()) state.push_back(1);
        state[i] |= kLive;
        cursor = (i + 1) % max;
        live += 1;
        return Id(i);
    }
    void Free(uint32_t i) {
        state[i] = Generation(i) % 255 + 1;
        live -= 1;
    }
    bool Live(uint32_t i) const { return i < state.size() && state[i] & kLive; }
    uint32_t Generation(uint32_t i) const { return i < state.size() ? state[i] & 255 : 1; }
    uint32_t Id(uint32_t i) const { return Generation(i) << 24 | i; }
    uint32_t Find(uint32_t id) const { // or kNone
        uint32_t i = id & 0xffffff;
        return Live(i) && Id(i) == id ? i : kNone;
    }

    uint32_t max;
    std::vector<uint32_t> state; // the generation, and kLive
    uint32_t cursor = 0, live = 0;
};

// What can change about a body besides how it moves, and what it is made of. Snapshots hold these byte for byte.
struct BodyRecord {
    uint32_t motion;
    float mass, friction, restitution, linear_damping, angular_damping, gravity;
    uint32_t layer, mask, group;
    uint32_t is_sensor; // 0 or 1
    uint32_t swept;     // 0 or 1, as long as the body lives
    uint32_t part_count;
};
// Where a kinematic body goes in the next step, or went in the last one.
struct Goal {
    enum : uint32_t { None, Ahead, Reached }; // a body that reached its goal stops there, unless it is given another
    uint32_t state = None;
    SgV3 pos = {};
    SgQuat rot = { 0, 0, 0, 1 };
};
struct GoalRecord { uint32_t index; Goal goal; };
struct BodyEntry {
    BodyRecord rec;
    std::vector<SgShape> parts;
    Goal goal;
    bool listed = false; // in World::goals
};

struct ColliderEntry {
    colliders::FormRef form;
    uint32_t uses = 0; // parts of bodies
    uint32_t removed = 0;
};
struct ColliderRecord {
    colliders::Name name;
    uint32_t kind, removed;
    uint64_t bytes; // how long the shape itself is at the end of the snapshot; 0 when the snapshot is light
};

struct JointRecord {
    SgJointDesc desc;
    SgJointDrive drive; // the last one; its id is the joint's
};
struct JointEntry {
    JointRecord rec;
    Ref<TwoBodyConstraint> made;
};

template <class T> bool same_bytes(const T &a, const T &b) { return !std::memcmp(&a, &b, sizeof(T)); }

// A snapshot is this and then: the collider slots and a ColliderRecord for each live one, the body slots, a BodyRecord for
// each live one, all their parts, the joint slots, a JointRecord for each joint in Jolt's order, which decides the order they
// are solved in, the pairs told apart, the goals, the contacts and overlaps of the last step, Jolt's own state, and the
// colliders' shapes as Jolt writes them.
struct SnapshotHeader {
    uint32_t magic, format;
    uint64_t jolt; // version and build options, which decide what Jolt writes
    uint64_t hash; // of the header, with 0 here, and of all that follows it
    uint32_t body_slots, body_cursor, bodies, parts;
    uint32_t joint_slots, joint_cursor, joints, pairs;
    uint32_t contacts, dropped_contacts;
    uint32_t overlaps, dropped_overlaps;
    uint32_t collider_slots, collider_cursor, colliders, goals;
};
constexpr uint32_t kSnapshotMagic = 0x504a4753; // "SGJP"
constexpr uint32_t kSnapshotFormat = 6;

uint64_t snapshot_hash(SnapshotHeader h, const uint8_t *body, size_t size) {
    uint64_t hash = 0xcbf29ce484222325u ^ size;
    auto mix = [&hash](const uint8_t *bytes, size_t count) {
        for (size_t at = 0; at < count; at += 8) {
            uint64_t v = 0;
            std::memcpy(&v, bytes + at, std::min<size_t>(8, count - at));
            hash = (hash ^ v) * 0x9e3779b97f4a7c15u;
            hash ^= hash >> 32;
        }
    };
    h.hash = 0;
    mix(reinterpret_cast<const uint8_t *>(&h), sizeof h);
    mix(body, size);
    return hash;
}

// Besides the thread that steps. More of them only wait for each other: with 31, the heap of 100 in examples/sandbox_ragdoll
// takes half as long again, and five times the processor time (ADR 0012). What a step computes does not depend on it.
constexpr int kMostWorkers = 7;

struct World {
    TempAllocatorImpl temp_allocator;
    JobSystemThreadPool job_system;
    Filters filters;
    ContactRecorder contacts;
    PhysicsSystem physics;
    Slots body_slots { kMaxBodies }, joint_slots { kMaxJoints };
    std::vector<BodyEntry> bodies; // by index
    std::vector<JointEntry> joints;
    Slots collider_slots { kMaxColliders };
    std::vector<ColliderEntry> colliders; // by index
    std::vector<colliders::FormRef> retired; // gone, but a light snapshot may name them; oldest first
    std::vector<uint32_t> goals; // bodies that have one or had one just now
    std::vector<uint8_t> moved;  // by body index, during a call: its contacts are stale
    std::vector<uint8_t> snapshot; // the last one saved
    bool optimize = false; // the broad phase, before the next step: bodies were added to it one by one
    uint32_t added = 0;    // since the broad phase was last tidied
    uint32_t step_errors = 0, rejected_bodies = 0, rejected_joints = 0, rejected_cmds = 0, rejected_colliders = 0;
    uint32_t last_reject = SG_REJECT_NONE, last_reject_at = 0;

    World()
        : temp_allocator(64 * 1024 * 1024), // memory it never needs is never touched
          job_system(cMaxPhysicsJobs, cMaxPhysicsBarriers,
                     std::clamp((int)std::thread::hardware_concurrency() - 1, 1, kMostWorkers)),
          bodies(kMaxBodies), joints(kMaxJoints), colliders(kMaxColliders), moved(kMaxBodies) {
        goals.reserve(kMaxBodies);
        Start();
    }

    void Start() {
        const uint cBodyMutexes = 0; // Jolt's default
        physics.Init(kMaxBodies, cBodyMutexes, kMaxBodyPairs, kMaxContacts, filters, filters, filters);
        physics.SetGravity(Vec3(0.0f, -9.81f, 0.0f));
        // Jolt's own 2 leave limbs bent well past their limits under a heap. It stops early when nothing is off.
        PhysicsSettings settings;
        settings.mNumPositionSteps = 6;
        physics.SetPhysicsSettings(settings);
        physics.SetContactListener(&contacts);
    }

    BodyInterface &Interface() { return physics.GetBodyInterfaceNoLock(); }
    // By index, of a live body.
    BodyID IdOf(uint32_t i) const { return BodyID(body_slots.Id(i)); }
    Body &BodyAt(uint32_t i) const { return *physics.GetBodyLockInterfaceNoLock().TryGetBody(IdOf(i)); }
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

bool sane(std::initializer_list<float> numbers) {
    for (float x : numbers)
        if (!(std::fabs(x) <= kMost)) return false;
    return true;
}
bool sane(const SgV3 &v) { return sane({ v.x, v.y, v.z }); }

Vec3 vec(const SgV3 &v) { return Vec3(v.x, v.y, v.z); }
Quat quat(const SgQuat &q) { return Quat(q.x, q.y, q.z, q.w); }
SgV3 from(Vec3 v) { return { v.GetX(), v.GetY(), v.GetZ() }; }
SgQuat from(Quat q) { return { q.GetX(), q.GetY(), q.GetZ(), q.GetW() }; }

// Any length but none will do: rotations drift.
bool make_unit(SgQuat &q) {
    const float length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (!(length > 1.0e-6f && length <= kMost)) return false;
    if (std::fabs(length - 1.0f) > 1.0e-6f) q = { q.x / length, q.y / length, q.z / length, q.w / length };
    return true;
}

// Colliders that are gone, for the light snapshots that name them.
colliders::FormRef find_retired(const World &w, const colliders::Name &name) {
    for (const colliders::FormRef &f : w.retired)
        if (f->name == name) return f;
    return nullptr;
}

void retire(World &w, const colliders::FormRef &form) {
    if (find_retired(w, form->name)) return;
    w.retired.push_back(form);
    size_t bytes = 0;
    for (const colliders::FormRef &f : w.retired) bytes += f->Bytes();
    for (; bytes > kMostRetired; w.retired.erase(w.retired.begin())) bytes -= w.retired.front()->Bytes();
}

uint32_t reject(World &w, uint32_t &count, uint32_t why, size_t at) {
    count += 1;
    w.last_reject = why;
    w.last_reject_at = (uint32_t)at;
    return 0;
}

// These `check` functions put what they are given in one form and return SG_REJECT_*.
uint32_t check(const World &w, SgShape &s, bool cast = false) {
    if (colliders::is_collider(s.kind)) {
        if (cast) return SG_REJECT_CAST;
        const uint32_t i = w.collider_slots.Find(s.collider);
        if (i == kNone || w.colliders[i].removed || w.colliders[i].form->kind != s.kind) return SG_REJECT_COLLIDER;
        if (!sane(s.pos)) return SG_REJECT_NOT_FINITE;
        if (!make_unit(s.rot)) return SG_REJECT_ROTATION;
        s.size = from(w.colliders[i].form->shape->GetLocalBounds().GetExtent());
        return SG_REJECT_NONE;
    }
    if (s.kind > (cast ? SG_SHAPE_POINT : SG_SHAPE_CAPSULE)) return SG_REJECT_KIND;
    if (s.collider) return SG_REJECT_COLLIDER;
    if (!sane(s.size) || !sane(s.pos)) return SG_REJECT_NOT_FINITE;
    if (!make_unit(s.rot)) return SG_REJECT_ROTATION;
    if (s.kind == SG_SHAPE_CAPSULE && s.size.y == 0.0f) s.kind = SG_SHAPE_SPHERE;
    switch (s.kind) {
        case SG_SHAPE_SPHERE: s.size.y = s.size.z = s.size.x; break;
        case SG_SHAPE_CAPSULE: s.size.z = s.size.x; break;
        case SG_SHAPE_POINT: return SG_REJECT_NONE;
    }
    return s.size.x > 0.0f && s.size.y > 0.0f && s.size.z > 0.0f ? SG_REJECT_NONE : SG_REJECT_SIZE;
}

uint32_t check(BodyRecord &r) {
    if (r.motion > SG_MOTION_KINEMATIC) return SG_REJECT_KIND;
    if (r.motion == SG_MOTION_FIXED) r.mass = 0.0f;
    if (!sane({ r.mass, r.friction, r.restitution, r.linear_damping, r.angular_damping, r.gravity })) return SG_REJECT_NOT_FINITE;
    if (std::min({ r.friction, r.restitution, r.linear_damping, r.angular_damping }) < 0.0f) return SG_REJECT_NOT_FINITE;
    // Nothing pushes a kinematic body, so it needs a mass only once it is let go.
    if (r.motion == SG_MOTION_KINEMATIC && r.mass == 0.0f) return SG_REJECT_NONE;
    return r.motion == SG_MOTION_FIXED || r.mass >= 1.0e-6f ? SG_REJECT_NONE : SG_REJECT_MASS;
}

RefConst<Shape> make_shape(const World &w, const SgShape &s) {
    switch (s.kind) {
        case SG_SHAPE_HULL: case SG_SHAPE_MESH: case SG_SHAPE_HEIGHTFIELD: return w.colliders[w.collider_slots.Find(s.collider)].form->shape;
        case SG_SHAPE_SPHERE: return new SphereShape(s.size.x);
        case SG_SHAPE_CAPSULE: return new CapsuleShape(s.size.y, s.size.x);
        default: { // Jolt refuses a box thinner than its rounded edge
            const Vec3 half = vec(s.size);
            return new BoxShape(half, std::min(cDefaultConvexRadius, half.ReduceMin()));
        }
    }
}

RefConst<Shape> make_shape(const World &w, const std::vector<SgShape> &parts) {
    if (parts.size() == 1) {
        const SgShape &s = parts[0];
        if (vec(s.pos) == Vec3::sZero() && quat(s.rot) == Quat::sIdentity()) return make_shape(w, s);
        return new RotatedTranslatedShape(vec(s.pos), quat(s.rot), make_shape(w, s));
    }
    StaticCompoundShapeSettings all;
    for (const SgShape &s : parts) all.AddShape(vec(s.pos), quat(s.rot), make_shape(w, s));
    ShapeSettings::ShapeResult made = all.Create();
    return made.HasError() ? nullptr : made.Get();
}

EAllowedDOFs dofs_of(uint32_t motion) {
    const EAllowedDOFs slide = EAllowedDOFs::TranslationX | EAllowedDOFs::TranslationY | EAllowedDOFs::TranslationZ;
    return motion == SG_MOTION_UPRIGHT ? slide : EAllowedDOFs::All;
}

// The same record always gives the same body, whether it was just made or changed: a restore relies on it.
void apply(World &w, uint32_t index, Body &body) {
    const BodyRecord &r = w.bodies[index].rec;
    w.filters.of[index] = { r.layer, r.mask, r.group, r.motion == SG_MOTION_FIXED };
    body.SetFriction(r.friction);
    body.SetRestitution(r.restitution);
    if (!body.IsDynamic() && r.motion != SG_MOTION_KINEMATIC) return;
    MotionProperties &m = *body.GetMotionProperties();
    m.SetLinearDamping(r.linear_damping);
    m.SetAngularDamping(r.angular_damping);
    m.SetGravityFactor(r.gravity);
    MassProperties mass = body.GetShape()->GetMassProperties();
    mass.ScaleToMass(r.mass > 0.0f ? r.mass : 1.0f);
    mass.mInertia(3, 3) = 1.0f;
    m.SetMassProperties(dofs_of(r.motion), mass);
}

bool has_surface(const std::vector<SgShape> &parts) {
    return std::any_of(parts.begin(), parts.end(), [](const SgShape &s) { return colliders::is_surface(s.kind); });
}

// Makes what `w.bodies[index]` describes, under `id`.
bool make_body(World &w, uint32_t index, BodyID id, RVec3 pos, Quat rot) {
    const BodyEntry &e = w.bodies[index];
    const bool moving = e.rec.motion != SG_MOTION_FIXED;
    RefConst<Shape> shape = make_shape(w, e.parts);
    if (!shape) return false;
    w.filters.of[index].fixed = !moving;
    // Jolt's static sensors lose a body that falls asleep in them. A kinematic one stays awake and keeps it.
    const bool sensor = e.rec.is_sensor;
    const EMotionType type = !moving && !sensor ? EMotionType::Static : e.rec.motion == SG_MOTION_DYNAMIC || e.rec.motion == SG_MOTION_UPRIGHT ? EMotionType::Dynamic : EMotionType::Kinematic;
    BodyCreationSettings settings(shape, pos, rot, type, (ObjectLayer)index);
    settings.mIsSensor = sensor;
    settings.mMotionQuality = e.rec.swept ? EMotionQuality::LinearCast : EMotionQuality::Discrete;
    // Without it, what rolls over a mesh trips over the seams between its triangles.
    settings.mEnhancedInternalEdgeRemoval = has_surface(e.parts);
    if (moving) {
        settings.mAllowedDOFs = dofs_of(e.rec.motion);
        settings.mOverrideMassProperties = EOverrideMassProperties::CalculateInertia;
        settings.mMassPropertiesOverride.mMass = e.rec.mass > 0.0f ? e.rec.mass : 1.0f;
    }
    // Every body that is added takes a node of the broad phase's tree, which only a step or this gives back.
    if (++w.added >= kMaxBodies / 2) {
        w.physics.OptimizeBroadPhase();
        w.added = 0;
    }
    BodyInterface &bi = w.Interface();
    Body *body = bi.CreateBodyWithID(id, settings);
    if (!body) return false;
    apply(w, index, *body);
    bi.AddBody(id, moving || sensor ? EActivation::Activate : EActivation::DontActivate);
    w.optimize |= !moving;
    return true;
}

void free_collider(World &w, uint32_t i) {
    colliders::FormRef form = std::move(w.colliders[i].form);
    w.colliders[i] = {};
    w.collider_slots.Free(i);
    if (form->lent) retire(w, form);
}

// Counts the colliders of these parts as used by one more body, or one less.
void use(World &w, const std::vector<SgShape> &parts, bool more) {
    for (const SgShape &s : parts) {
        if (!s.collider) continue;
        const uint32_t i = s.collider & 0xffffff;
        ColliderEntry &c = w.colliders[i];
        c.uses += more ? 1 : -1;
        if (c.uses == 0 && c.removed) free_collider(w, i);
    }
}

// The collider with that name, or the one that `make` gives.
template <class Make> uint32_t add_collider(World &w, const colliders::Name &name, uint32_t why, Make make) {
    for (uint32_t i = 0; i < w.collider_slots.state.size(); ++i) {
        if (!w.collider_slots.Live(i) || !(w.colliders[i].form->name == name)) continue;
        w.colliders[i].removed = 0;
        return w.collider_slots.Id(i);
    }
    const uint32_t index = w.collider_slots.Next();
    if (index == kMaxColliders) return reject(w, w.rejected_colliders, SG_REJECT_COLLIDERS_FULL, 0);
    colliders::FormRef form = find_retired(w, name);
    if (!form) form = make();
    if (!form) return reject(w, w.rejected_colliders, why, 0);
    w.colliders[index] = { form };
    return w.collider_slots.Take(index);
}

uint32_t add_body(World &w, const SgBodyDesc &d, const SgShape *parts, size_t part_count, size_t at) {
    auto refuse = [&](uint32_t why) { return reject(w, w.rejected_bodies, why, at); };
    BodyEntry e;
    if (d.part_count == 0) e.parts = { d.shape };
    else if (d.part_count > kMaxParts || d.first_part > part_count || d.part_count > part_count - d.first_part) return refuse(SG_REJECT_PARTS);
    else e.parts.assign(parts + d.first_part, parts + d.first_part + d.part_count);
    for (SgShape &s : e.parts) {
        if (uint32_t why = check(w, s)) return refuse(why);
        if (colliders::is_surface(s.kind) && (d.motion != SG_MOTION_FIXED || d.is_sensor)) return refuse(SG_REJECT_SURFACE);
    }
    e.rec = { d.motion, d.mass, d.friction, d.restitution, d.linear_damping, d.angular_damping, d.gravity, d.layer, d.mask, d.group, d.is_sensor != 0, d.swept && !d.is_sensor && d.motion != SG_MOTION_FIXED, (uint32_t)e.parts.size() };
    if (uint32_t why = check(e.rec)) return refuse(why);
    SgQuat rot = d.rot;
    if (!sane(d.pos)) return refuse(SG_REJECT_NOT_FINITE);
    if (!make_unit(rot)) return refuse(SG_REJECT_ROTATION);

    const uint32_t index = w.body_slots.Next();
    if (index == kMaxBodies) return refuse(SG_REJECT_FULL);
    e.listed = w.bodies[index].listed;
    w.bodies[index] = std::move(e);
    if (!make_body(w, index, BodyID(w.body_slots.Id(index)), RVec3(vec(d.pos)), quat(rot))) return refuse(SG_REJECT_SIZE);
    use(w, w.bodies[index].parts, true);
    return w.body_slots.Take(index);
}

uint32_t add_box(World &w, uint32_t motion, SgV3 pos, SgV3 half, float mass, float friction, float restitution) {
    SgBodyDesc d = {};
    d.motion = motion;
    d.shape = { SG_SHAPE_BOX, half, {}, { 0, 0, 0, 1 }, 0 };
    d.pos = pos;
    d.rot = { 0, 0, 0, 1 };
    d.mass = mass;
    d.friction = friction;
    d.restitution = restitution;
    d.linear_damping = 0.08f;
    d.angular_damping = 0.25f;
    d.gravity = 1.0f;
    d.layer = 1;
    d.mask = ~0u;
    return add_body(w, d, nullptr, 0, 0);
}

// Wakes all that touches the body, as it may be resting on it. Nothing rests on a sensor.
void wake_around(World &w, uint32_t index) {
    if (w.bodies[index].rec.is_sensor) return;
    AABox box = w.BodyAt(index).GetWorldSpaceBounds();
    box.ExpandBy(Vec3::sReplicate(0.05f));
    w.Interface().ActivateBodiesInAABox(box, BroadPhaseLayerFilter(), ObjectLayerFilter());
}

// Free ranges come out as Jolt wants them.
bool check_range(float &lo, float &hi, float most, float free) {
    if (!(lo <= hi)) return false;
    if (lo <= -most) lo = -free;
    if (hi >= most) hi = free;
    return true;
}

uint32_t check(World &w, SgJointDesc &d) {
    if (d.kind > SG_JOINT_SIX_DOF) return SG_REJECT_KIND;
    bool moves = false;
    for (uint32_t id : { d.a, d.b }) {
        if (id == 0) continue;
        const uint32_t i = w.body_slots.Find(id);
        if (i == kNone) return SG_REJECT_UNKNOWN_BODY;
        moves |= w.bodies[i].rec.motion != SG_MOTION_FIXED;
    }
    if (d.a == d.b || !moves) return SG_REJECT_PAIR;
    if (!sane(d.pos_a) || !sane(d.pos_b) || !sane(d.angle_min) || !sane(d.angle_max) || !sane(d.move_min) || !sane(d.move_max)) return SG_REJECT_NOT_FINITE;
    if (!make_unit(d.rot_a) || !make_unit(d.rot_b)) return SG_REJECT_ROTATION;
    d.collide = d.collide != 0;

    if (d.kind == SG_JOINT_FIXED) d.angle_min = d.angle_max = {};
    if (d.kind == SG_JOINT_HINGE) d.angle_min.y = d.angle_min.z = d.angle_max.y = d.angle_max.z = 0.0f;
    if (d.kind != SG_JOINT_SIX_DOF) d.move_min = d.move_max = {};
    SgV3 &lo = d.angle_min, &hi = d.angle_max;
    if (!check_range(lo.x, hi.x, JPH_PI, JPH_PI) || !check_range(lo.y, hi.y, JPH_PI, JPH_PI) || !check_range(lo.z, hi.z, JPH_PI, JPH_PI)) return SG_REJECT_LIMITS;
    if (d.kind == SG_JOINT_HINGE && !(lo.x <= 0.0f && hi.x >= 0.0f)) return SG_REJECT_LIMITS;
    if (d.kind == SG_JOINT_SWING_TWIST && !(lo.y == -hi.y && lo.z == -hi.z)) return SG_REJECT_LIMITS;
    // Jolt holds an axis without a range at zero.
    for (auto range : { std::tie(lo.x, hi.x), std::tie(lo.y, hi.y), std::tie(lo.z, hi.z), std::tie(d.move_min.x, d.move_max.x), std::tie(d.move_min.y, d.move_max.y), std::tie(d.move_min.z, d.move_max.z) })
        if (std::get<0>(range) == std::get<1>(range) && std::get<0>(range) != 0.0f) return SG_REJECT_LIMITS;
    if (!check_range(d.move_min.x, d.move_max.x, kMost, kMost) || !check_range(d.move_min.y, d.move_max.y, kMost, kMost)
        || !check_range(d.move_min.z, d.move_max.z, kMost, kMost)) return SG_REJECT_LIMITS;
    return SG_REJECT_NONE;
}

uint32_t check(uint32_t joint_kind, SgJointDrive &d) {
    if (d.motor > SG_MOTOR_BOTH) return SG_REJECT_KIND;
    if (joint_kind == SG_JOINT_FIXED) return SG_REJECT_MOTOR;
    if (!sane(d.spin) || !sane(d.pos) || !sane(d.vel) || !sane({ d.frequency, d.damping, d.max_torque, d.max_force, d.friction })) return SG_REJECT_NOT_FINITE;
    if (std::min({ d.frequency, d.damping, d.max_torque, d.max_force, d.friction }) < 0.0f) return SG_REJECT_NOT_FINITE;
    if (!make_unit(d.rot)) return SG_REJECT_ROTATION;
    d.body_space = d.body_space != 0;
    return SG_REJECT_NONE;
}

// Makes Jolt's constraint for the description. Our frames start at a body's origin, and Jolt's at its centre of mass.
Ref<TwoBodyConstraint> make_constraint(World &w, uint32_t index) {
    const SgJointDesc &d = w.joints[index].rec.desc;
    Body &a = d.a ? w.BodyAt(w.body_slots.Find(d.a)) : Body::sFixedToWorld;
    Body &b = d.b ? w.BodyAt(w.body_slots.Find(d.b)) : Body::sFixedToWorld;
    const RVec3 pos_a(vec(d.pos_a) - a.GetShape()->GetCenterOfMass()), pos_b(vec(d.pos_b) - b.GetShape()->GetCenterOfMass());
    const Quat rot_a = quat(d.rot_a), rot_b = quat(d.rot_b);
    const SgV3 &lo = d.angle_min, &hi = d.angle_max;
    Ref<TwoBodyConstraint> made;
    if (d.kind == SG_JOINT_FIXED) {
        FixedConstraintSettings s;
        s.mSpace = EConstraintSpace::LocalToBodyCOM;
        s.mPoint1 = pos_a; s.mAxisX1 = rot_a.RotateAxisX(); s.mAxisY1 = rot_a.RotateAxisY();
        s.mPoint2 = pos_b; s.mAxisX2 = rot_b.RotateAxisX(); s.mAxisY2 = rot_b.RotateAxisY();
        made = s.Create(a, b);
    } else if (d.kind == SG_JOINT_HINGE) {
        HingeConstraintSettings s;
        s.mSpace = EConstraintSpace::LocalToBodyCOM;
        s.mPoint1 = pos_a; s.mHingeAxis1 = rot_a.RotateAxisX(); s.mNormalAxis1 = rot_a.RotateAxisY();
        s.mPoint2 = pos_b; s.mHingeAxis2 = rot_b.RotateAxisX(); s.mNormalAxis2 = rot_b.RotateAxisY();
        s.mLimitsMin = lo.x; s.mLimitsMax = hi.x;
        made = s.Create(a, b);
    } else if (d.kind == SG_JOINT_SWING_TWIST) {
        SwingTwistConstraintSettings s;
        s.mSpace = EConstraintSpace::LocalToBodyCOM;
        s.mPosition1 = pos_a; s.mTwistAxis1 = rot_a.RotateAxisX(); s.mPlaneAxis1 = rot_a.RotateAxisZ();
        s.mPosition2 = pos_b; s.mTwistAxis2 = rot_b.RotateAxisX(); s.mPlaneAxis2 = rot_b.RotateAxisZ();
        // Jolt makes its y axis from these two.
        s.mPlaneHalfConeAngle = hi.y; s.mNormalHalfConeAngle = hi.z;
        s.mTwistMinAngle = lo.x; s.mTwistMaxAngle = hi.x;
        made = s.Create(a, b);
    } else {
        using S = SixDOFConstraintSettings;
        S s;
        s.mSpace = EConstraintSpace::LocalToBodyCOM;
        s.mPosition1 = pos_a; s.mAxisX1 = rot_a.RotateAxisX(); s.mAxisY1 = rot_a.RotateAxisY();
        s.mPosition2 = pos_b; s.mAxisX2 = rot_b.RotateAxisX(); s.mAxisY2 = rot_b.RotateAxisY();
        s.mSwingType = lo.y == -hi.y && lo.z == -hi.z ? ESwingType::Cone : ESwingType::Pyramid;
        for (int i = 0; i < 3; ++i) {
            const float from = vec(d.move_min)[i], to = vec(d.move_max)[i];
            s.mLimitMin[S::TranslationX + i] = from <= -kMost ? -FLT_MAX : from;
            s.mLimitMax[S::TranslationX + i] = to >= kMost ? FLT_MAX : to;
            s.mLimitMin[S::RotationX + i] = vec(lo)[i];
            s.mLimitMax[S::RotationX + i] = vec(hi)[i];
        }
        made = s.Create(a, b);
    }
    made->SetUserData(index);
    return made;
}

float twist_of(Quat q) { return CenterAngleAroundZero(2.0f * std::atan2(q.GetX(), q.GetW())); }

void apply_drive(JointEntry &j) {
    const SgJointDrive &d = j.rec.drive;
    const EMotorState state = (EMotorState)d.motor;
    const MotorSettings motor(ESpringMode::FrequencyAndDamping, d.frequency, d.damping, d.max_force, d.max_torque);
    const Quat rot = quat(d.rot);
    const Vec3 spin = vec(d.spin);
    if (j.rec.desc.kind == SG_JOINT_HINGE) {
        HingeConstraint &c = static_cast<HingeConstraint &>(*j.made);
        c.GetMotorSettings() = motor;
        c.SetMaxFrictionTorque(d.friction);
        c.SetMotorState(state);
        if (d.body_space) c.SetTargetOrientationBS(rot);
        else c.SetTargetAngle(twist_of(rot));
        c.SetTargetAngularVelocity(d.body_space ? spin.Dot(c.GetLocalSpaceHingeAxis2()) : spin.GetX());
    } else if (j.rec.desc.kind == SG_JOINT_SWING_TWIST) {
        SwingTwistConstraint &c = static_cast<SwingTwistConstraint &>(*j.made);
        c.GetSwingMotorSettings() = c.GetTwistMotorSettings() = motor;
        c.SetMaxFrictionTorque(d.friction);
        c.SetSwingMotorState(state);
        c.SetTwistMotorState(state);
        if (d.body_space) { c.SetTargetOrientationBS(rot); c.SetTargetAngularVelocityBS(spin); }
        else { c.SetTargetOrientationCS(rot); c.SetTargetAngularVelocityCS(spin); }
    } else if (j.rec.desc.kind == SG_JOINT_SIX_DOF) {
        SixDOFConstraint &c = static_cast<SixDOFConstraint &>(*j.made);
        for (int i = 0; i < SixDOFConstraint::EAxis::Num; ++i) {
            const auto axis = (SixDOFConstraint::EAxis)i;
            c.GetMotorSettings(axis) = motor;
            if (i >= SixDOFConstraint::EAxis::RotationX) c.SetMaxFriction(axis, d.friction);
            c.SetMotorState(axis, c.IsFixedAxis(axis) ? EMotorState::Off : state);
        }
        if (d.body_space) c.SetTargetOrientationBS(rot);
        else c.SetTargetOrientationCS(rot);
        c.SetTargetAngularVelocityCS(d.body_space ? Mat44(c.GetConstraintToBody2Matrix()).Multiply3x3Transposed(spin) : spin);
        c.SetTargetPositionCS(vec(d.pos));
        c.SetTargetVelocityCS(vec(d.vel));
    }
}

// Whether two bodies pass through each other because a joint holds them.
void update_joined(World &w, const SgJointDesc &d) {
    if (!d.a || !d.b) return;
    bool joined = false;
    for (uint32_t i = 0; i < w.joint_slots.state.size() && !joined; ++i) {
        const SgJointDesc &o = w.joints[i].rec.desc;
        joined = w.joint_slots.Live(i) && !o.collide && ((o.a == d.a && o.b == d.b) || (o.a == d.b && o.b == d.a));
    }
    w.filters.joined.Set(w.body_slots.Find(d.a), w.body_slots.Find(d.b), joined);
}

void wake_joined(World &w, const SgJointDesc &d) {
    for (uint32_t id : { d.a, d.b })
        if (id) w.Interface().ActivateBody(BodyID(id));
}

uint32_t add_joint(World &w, SgJointDesc d, size_t at) {
    if (uint32_t why = check(w, d)) return reject(w, w.rejected_joints, why, at);
    const uint32_t index = w.joint_slots.Next();
    if (index == kMaxJoints) return reject(w, w.rejected_joints, SG_REJECT_JOINTS_FULL, at);
    JointEntry &j = w.joints[index];
    j.rec = {};
    j.rec.desc = d;
    j.rec.drive.id = w.joint_slots.Take(index);
    j.rec.drive.rot.w = 1.0f;
    j.made = make_constraint(w, index);
    w.physics.AddConstraint(j.made);
    if (!d.collide && d.a && d.b) w.filters.joined.Set(w.body_slots.Find(d.a), w.body_slots.Find(d.b), true);
    wake_joined(w, d);
    return j.rec.drive.id;
}

void remove_joint(World &w, uint32_t index) {
    JointEntry &j = w.joints[index];
    w.physics.RemoveConstraint(j.made);
    j.made = nullptr;
    w.joint_slots.Free(index);
    update_joined(w, j.rec.desc);
    wake_joined(w, j.rec.desc);
}

// The body only: its joints are gone already.
void drop_body(World &w, uint32_t index) {
    BodyInterface &bi = w.Interface();
    bi.RemoveBody(w.IdOf(index));
    bi.DestroyBody(w.IdOf(index));
    w.filters.apart.Clear(index);
    w.filters.joined.Clear(index);
    w.bodies[index].goal.state = Goal::None;
}

void set_goal(World &w, uint32_t index, const Goal &goal) {
    BodyEntry &e = w.bodies[index];
    e.goal = goal;
    if (!e.listed) w.goals.push_back(index);
    e.listed = true;
}

// Sends the kinematic bodies on their way, and stops those that arrived and were not told to go on.
void pursue_goals(World &w, float dt) {
    BodyInterface &bi = w.Interface();
    std::sort(w.goals.begin(), w.goals.end()); // the order in which they wake matters
    size_t kept = 0;
    for (uint32_t index : w.goals) {
        Goal &g = w.bodies[index].goal;
        const bool ahead = g.state == Goal::Ahead;
        if (g.state != Goal::None) {
            const Body &body = w.BodyAt(index);
            // One that is there already may sleep.
            const Vec3 way = vec(g.pos) - Vec3(body.GetPosition());
            const Vec3 turn = (quat(g.rot) * body.GetRotation().Conjugated()).GetXYZ();
            const float close = 1.0e-6f * std::max(1.0f, vec(g.pos).Length());
            if (ahead && (way.Length() > close || turn.Length() > 1.0e-6f)) bi.MoveKinematic(w.IdOf(index), RVec3(vec(g.pos)), quat(g.rot), dt);
            else bi.SetLinearAndAngularVelocity(w.IdOf(index), Vec3::sZero(), Vec3::sZero());
        }
        g.state = ahead ? Goal::Reached : Goal::None;
        if (ahead) w.goals[kept++] = index;
        else w.bodies[index].listed = false;
    }
    w.goals.resize(kept);
}

// Contacts from before a body went elsewhere, or moves in another way, say nothing about it now.
void forget_moved(World &w) {
    w.contacts.Forget([&](uint32_t id) { return w.moved[id & 0xffffff] != 0; });
    std::fill(w.moved.begin(), w.moved.end(), 0);
}

SgJointObs observe(const World &w, uint32_t index) {
    const JointEntry &j = w.joints[index];
    const SgJointDesc &d = j.rec.desc;
    auto world_of_body = [&](uint32_t id) { return id ? w.BodyAt(w.body_slots.Find(id)).GetWorldTransform() : RMat44::sIdentity(); };
    auto rot_of_body = [&](uint32_t id) { return id ? w.BodyAt(w.body_slots.Find(id)).GetRotation() : Quat::sIdentity(); };
    const Vec3 at_a(world_of_body(d.a) * vec(d.pos_a)), at_b(world_of_body(d.b) * vec(d.pos_b));
    const Quat frame = (rot_of_body(d.a) * quat(d.rot_a)).Normalized();
    const Quat q = (frame.Conjugated() * rot_of_body(d.b) * quat(d.rot_b)).Normalized();

    const Vec3 apart = frame.InverseRotate(at_b - at_a);
    const Vec3 allowed = Vec3::sMin(Vec3::sMax(apart, vec(d.move_min)), vec(d.move_max));

    // What Jolt itself would pull the joint back to.
    SwingTwistConstraintPart limits;
    limits.SetSwingType(d.angle_min.y == -d.angle_max.y && d.angle_min.z == -d.angle_max.z ? ESwingType::Cone : ESwingType::Pyramid);
    limits.SetLimits(d.angle_min.x, d.angle_max.x, d.angle_min.y, d.angle_max.y, d.angle_min.z, d.angle_max.z);
    Quat swing, twist;
    q.GetSwingTwist(swing, twist);
    uint clamped;
    limits.ClampSwingTwist(swing, twist, clamped);
    const Quat off = (swing * twist).Conjugated() * q;

    float motor = 0.0f;
    if (d.kind == SG_JOINT_HINGE) motor = std::fabs(static_cast<const HingeConstraint &>(*j.made).GetTotalLambdaMotor());
    if (d.kind == SG_JOINT_SWING_TWIST) motor = static_cast<const SwingTwistConstraint &>(*j.made).GetTotalLambdaMotor().Length();
    if (d.kind == SG_JOINT_SIX_DOF) motor = static_cast<const SixDOFConstraint &>(*j.made).GetTotalLambdaMotorRotation().Length();
    return {
        j.rec.drive.id, d.a, d.b, d.kind, from(q), (apart - allowed).Length(),
        clamped ? 2.0f * std::atan2(off.GetXYZ().Length(), std::fabs(off.GetW())) : 0.0f, motor,
        from(at_a), from(at_b), from(frame), d.angle_min, d.angle_max,
    };
}

// Which bodies a cast can hit.
class CastFilter final : public ObjectLayerFilter {
public:
    CastFilter(const World &w, const SgCast &c) : mWorld(w), mCast(c), mIgnore(w.body_slots.Find(c.ignore_body)) {}
    bool ShouldCollide(ObjectLayer i) const override {
        const Filter &f = mWorld.filters.of[i];
        return (f.layer & mCast.mask) && i != mIgnore && !(mCast.ignore_group && f.group == mCast.ignore_group);
    }

private:
    const World &mWorld;
    const SgCast &mCast;
    uint32_t mIgnore;
};

SgCastHit cast(const World &w, const SgCast &c, const SgShape &shape) {
    SgCastHit none = {};
    none.fraction = 1.0f;
    const NarrowPhaseQuery &query = w.physics.GetNarrowPhaseQueryNoLock();
    const CastFilter filter(w, c);
    const Vec3 start = vec(c.from), way = vec(c.to) - start;
    if (c.kind == SG_SHAPE_POINT) {
        const RRayCast ray { RVec3(start), way };
        ClosestHitCollisionCollector<CastRayCollector> found;
        query.CastRay(ray, RayCastSettings(), found, BroadPhaseLayerFilter(), filter);
        if (!found.HadHit()) return none;
        const RayCastResult &hit = found.mHit;
        const RVec3 at = ray.GetPointOnRay(hit.mFraction);
        const Vec3 normal = w.physics.GetBodyLockInterfaceNoLock().TryGetBody(hit.mBodyID)->GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, at);
        return { hit.mBodyID.GetIndexAndSequenceNumber(), hit.mFraction, from(Vec3(at)), from(normal) };
    }
    RefConst<Shape> made = make_shape(w, shape);
    ShapeCastSettings settings;
    settings.mReturnDeepestPoint = true;
    settings.mBackFaceModeConvex = EBackFaceMode::CollideWithBackFaces;
    settings.mBackFaceModeTriangles = EBackFaceMode::IgnoreBackFaces; // bodies and rays pass from behind too
    ClosestHitCollisionCollector<CastShapeCollector> hit;
    const RShapeCast moving = RShapeCast::sFromWorldTransform(made, Vec3::sReplicate(1.0f), RMat44::sRotationTranslation(quat(shape.rot), RVec3(start)), way);
    query.CastShape(moving, settings, RVec3(start), hit, BroadPhaseLayerFilter(), filter);
    if (!hit.HadHit()) return none;
    return {
        hit.mHit.mBodyID2.GetIndexAndSequenceNumber(), hit.mHit.mFraction, from(start + hit.mHit.mContactPointOn2),
        from(-hit.mHit.mPenetrationAxis.NormalizedOr(Vec3::sAxisY())),
    };
}

// The joints in the order Jolt solves them.
std::vector<uint32_t> joint_order(const World &w) {
    std::vector<uint32_t> order;
    for (const Ref<Constraint> &c : w.physics.GetConstraints()) order.push_back((uint32_t)c->GetUserData());
    return order;
}

// Adds the shape as Jolt writes it, and returns its length.
uint64_t write_shape(std::vector<uint8_t> &out, const colliders::Form &form) {
    const size_t before = out.size();
    SnapshotStream stream(out);
    form.shape->SaveBinaryState(stream);
    return out.size() - before;
}

// Puts the hash of a finished snapshot into it.
void seal(std::vector<uint8_t> &snapshot) {
    SnapshotHeader h;
    std::memcpy(&h, snapshot.data(), sizeof h);
    h.hash = snapshot_hash(h, snapshot.data() + sizeof h, snapshot.size() - sizeof h);
    std::memcpy(snapshot.data(), &h, sizeof h);
}

// A snapshot's header and its colliders, once it is sure that the bytes are what `save` wrote. SG_RESTORE_*.
uint32_t read_colliders(SnapshotHeader &h, const uint8_t *snapshot, size_t size, std::vector<uint32_t> &slots, std::vector<ColliderRecord> &colliders) {
    if (size < sizeof h) return SG_RESTORE_DAMAGED;
    std::memcpy(&h, snapshot, sizeof h);
    if (h.magic != kSnapshotMagic) return SG_RESTORE_DAMAGED;
    if (h.format != kSnapshotFormat || h.jolt != JPH_VERSION_ID) return SG_RESTORE_VERSION;
    if (h.hash != snapshot_hash(h, snapshot + sizeof h, size - sizeof h)) return SG_RESTORE_DAMAGED;
    SnapshotStream in(snapshot + sizeof h, size - sizeof h);
    in.ReadAll(slots, h.collider_slots);
    in.ReadAll(colliders, h.colliders);
    return in.IsFailed() ? SG_RESTORE_DAMAGED : SG_RESTORE_OK;
}

// What this world has or had under that name.
colliders::FormRef find_form(const World &w, const colliders::Name &name) {
    for (uint32_t i = 0; i < w.collider_slots.state.size(); ++i)
        if (w.collider_slots.Live(i) && w.colliders[i].form->name == name) return w.colliders[i].form;
    return find_retired(w, name);
}

} // namespace

extern "C" {

void sausage_jolt_layout(uint32_t *out, size_t out_count) {
    const uint32_t sizes[] = {
        sizeof(SgBodyObs), sizeof(SgContactObs), sizeof(SgBodyCmd), sizeof(SgWorldStats), sizeof(SgShape), sizeof(SgBodyDesc),
        sizeof(SgBodyChange), sizeof(SgPairRule), sizeof(SgJointDesc), sizeof(SgJointDrive), sizeof(SgJointObs),
        sizeof(SgMassObs), sizeof(SgShapeObs), sizeof(SgCast), sizeof(SgCastHit),
        sizeof(SgOverlapPair), sizeof(SgColliderObs),
    };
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
    return add_box(world_of(world), SG_MOTION_FIXED, { px, py, pz }, { hx, hy, hz }, 0.0f, friction, 0.0f);
}

uint32_t sausage_jolt_add_dynamic_box(
    uint64_t world, float px, float py, float pz, float hx, float hy, float hz,
    float mass, float friction, float restitution) {
    return add_box(world_of(world), SG_MOTION_DYNAMIC, { px, py, pz }, { hx, hy, hz }, mass, friction, restitution);
}

uint32_t sausage_jolt_add_upright_box(
    uint64_t world, float px, float py, float pz, float hx, float hy, float hz, float mass, float friction) {
    return add_box(world_of(world), SG_MOTION_UPRIGHT, { px, py, pz }, { hx, hy, hz }, mass, friction, 0.0f);
}

uint32_t sausage_jolt_add_bodies(
    uint64_t world, const SgBodyDesc *descs, size_t desc_count, const SgShape *parts, size_t part_count,
    uint32_t *out_ids, size_t out_count) {
    World &w = world_of(world);
    uint32_t made = 0;
    // A body whose id nobody gets could never be removed.
    for (size_t i = 0; i < std::min(desc_count, out_count); ++i) {
        out_ids[i] = add_body(w, descs[i], parts, part_count, i);
        made += out_ids[i] != 0;
    }
    w.optimize |= made >= 32;
    return made;
}

uint32_t sausage_jolt_remove_bodies(uint64_t world, const uint32_t *ids, size_t count) {
    World &w = world_of(world);
    std::vector<bool> gone(kMaxBodies);
    uint32_t removed = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t index = w.body_slots.Find(ids[i]);
        if (index == kNone) { // also one named twice
            if (ids[i]) reject(w, w.rejected_cmds, SG_REJECT_UNKNOWN_BODY, i);
            continue;
        }
        if (gone[index]) continue;
        gone[index] = true;
        removed += 1;
    }
    if (removed == 0) return 0;
    auto is_gone = [&](uint32_t id) { return id != 0 && gone[id & 0xffffff]; };
    for (uint32_t i = 0; i < w.joint_slots.state.size(); ++i)
        if (w.joint_slots.Live(i) && (is_gone(w.joints[i].rec.desc.a) || is_gone(w.joints[i].rec.desc.b))) remove_joint(w, i);
    w.contacts.Forget(is_gone);
    for (uint32_t i = 0; i < kMaxBodies; ++i) {
        if (!gone[i]) continue;
        wake_around(w, i);
        drop_body(w, i);
        w.body_slots.Free(i);
        use(w, w.bodies[i].parts, false);
        w.bodies[i].parts.clear();
    }
    return removed;
}

// Bodies, joints and what they left behind: numbers, contacts, Jolt's tree and caches. After it the world does what a new one does.
void sausage_jolt_clear(uint64_t world) {
    World &w = world_of(world);
    for (uint32_t i : joint_order(w)) {
        w.physics.RemoveConstraint(w.joints[i].made);
        w.joints[i].made = nullptr;
    }
    for (uint32_t i = 0; i < w.body_slots.state.size(); ++i) {
        w.filters.apart.Clear(i);
        w.filters.joined.Clear(i);
        if (!w.body_slots.Live(i)) continue;
        drop_body(w, i);
        use(w, w.bodies[i].parts, false);
    }
    w.bodies.assign(kMaxBodies, {});
    w.joints.assign(kMaxJoints, {});
    w.body_slots = Slots(kMaxBodies);
    w.joint_slots = Slots(kMaxJoints);
    w.goals.clear();
    std::fill(w.moved.begin(), w.moved.end(), 0);
    w.contacts.Begin();
    w.optimize = false;
    w.added = 0;
    w.physics.~PhysicsSystem();
    new (&w.physics) PhysicsSystem();
    w.Start();
}

uint32_t sausage_jolt_add_convex_hull(uint64_t world, const SgV3 *points, size_t count, float radius) {
    World &w = world_of(world);
    auto refuse = [&](uint32_t why, size_t at) { return reject(w, w.rejected_colliders, why, at); };
    if (count < 4 || count > colliders::kMaxHullPoints) return refuse(SG_REJECT_HULL, 0);
    for (size_t i = 0; i < count; ++i)
        if (!sane(points[i])) return refuse(SG_REJECT_NOT_FINITE, i);
    if (!sane({ radius }) || radius < 0.0f) return refuse(SG_REJECT_NOT_FINITE, 0);
    colliders::Name name;
    const uint32_t kind = SG_SHAPE_HULL;
    name.Mix(&kind, sizeof kind);
    name.Mix(&radius, sizeof radius);
    name.Mix(points, count * sizeof *points);
    return add_collider(w, name, SG_REJECT_HULL, [&] { return colliders::hull(name, points, count, radius); });
}

uint32_t sausage_jolt_add_triangle_mesh(uint64_t world, const SgV3 *vertices, size_t vertex_count, const uint32_t *indices, size_t index_count) {
    World &w = world_of(world);
    auto refuse = [&](uint32_t why, size_t at) { return reject(w, w.rejected_colliders, why, at); };
    if (index_count == 0 || index_count % 3 != 0) return refuse(SG_REJECT_MESH, index_count);
    for (size_t i = 0; i < index_count; ++i)
        if (indices[i] >= vertex_count) return refuse(SG_REJECT_MESH, i);
    for (size_t i = 0; i < vertex_count; ++i)
        if (!sane(vertices[i])) return refuse(SG_REJECT_NOT_FINITE, i);
    colliders::Name name;
    const uint32_t kind = SG_SHAPE_MESH;
    name.Mix(&kind, sizeof kind);
    name.Mix(vertices, vertex_count * sizeof *vertices);
    name.Mix(indices, index_count * sizeof *indices);
    return add_collider(w, name, SG_REJECT_MESH, [&] { return colliders::mesh(name, vertices, vertex_count, indices, index_count); });
}

uint32_t sausage_jolt_add_heightfield(
    uint64_t world, const float *samples, size_t count, uint32_t side,
    float ox, float oy, float oz, float sx, float sy, float sz) {
    World &w = world_of(world);
    auto refuse = [&](uint32_t why, size_t at) { return reject(w, w.rejected_colliders, why, at); };
    if (side < colliders::kMinSamples || uint64_t(side) * side != count) return refuse(SG_REJECT_HEIGHTFIELD, 0);
    const SgV3 offset = { ox, oy, oz }, scale = { sx, sy, sz };
    if (!sane(offset) || !sane(scale)) return refuse(SG_REJECT_NOT_FINITE, 0);
    if (!(std::min({ sx, sy, sz }) > 0.0f)) return refuse(SG_REJECT_HEIGHTFIELD, 0);
    for (size_t i = 0; i < count; ++i)
        if (!sane({ samples[i] })) return refuse(SG_REJECT_NOT_FINITE, i);
    colliders::Name name;
    const uint32_t kind = SG_SHAPE_HEIGHTFIELD;
    name.Mix(&kind, sizeof kind);
    name.Mix(&offset, sizeof offset);
    name.Mix(&scale, sizeof scale);
    name.Mix(samples, count * sizeof *samples);
    return add_collider(w, name, SG_REJECT_HEIGHTFIELD, [&] { return colliders::heightfield(name, samples, side, offset, scale); });
}

uint32_t sausage_jolt_remove_colliders(uint64_t world, const uint32_t *ids, size_t count) {
    World &w = world_of(world);
    uint32_t removed = 0;
    for (size_t i = 0; i < count; ++i) {
        if (ids[i] == 0) continue;
        const uint32_t index = w.collider_slots.Find(ids[i]);
        if (index == kNone || w.colliders[index].removed) { reject(w, w.rejected_cmds, SG_REJECT_COLLIDER, i); continue; }
        w.colliders[index].removed = 1;
        if (w.colliders[index].uses == 0) free_collider(w, index);
        removed += 1;
    }
    return removed;
}

uint32_t sausage_jolt_capture_collider(uint64_t world, uint32_t id, SgV3 *out, size_t out_count) {
    World &w = world_of(world);
    const uint32_t index = w.collider_slots.Find(id);
    if (index == kNone) return 0;
    const std::vector<SgV3> &wire = colliders::wire(*w.colliders[index].form);
    std::copy_n(wire.begin(), std::min(wire.size(), out_count), out);
    return (uint32_t)wire.size();
}

uint32_t sausage_jolt_view_colliders(uint64_t world, SgColliderObs *out, size_t out_count) {
    const World &w = world_of(world);
    size_t n = 0;
    for (uint32_t i = 0; i < w.collider_slots.state.size(); ++i) {
        if (!w.collider_slots.Live(i)) continue;
        if (n < out_count) {
            const ColliderEntry &c = w.colliders[i];
            const Shape::Stats stats = c.form->shape->GetStats();
            const AABox box = c.form->shape->GetLocalBounds();
            const Vec3 center = c.form->shape->GetCenterOfMass();
            const uint32_t points = c.form->kind == SG_SHAPE_HULL ? static_cast<const ConvexHullShape &>(*c.form->shape).GetNumPoints() : 0;
            out[n] = { w.collider_slots.Id(i), c.form->kind, c.uses, c.removed, points, stats.mNumTriangles, (uint32_t)stats.mSizeBytes, from(center + box.mMin), from(center + box.mMax) };
        }
        n += 1;
    }
    return (uint32_t)n;
}

void sausage_jolt_change_bodies(uint64_t world, const SgBodyChange *changes, size_t count) {
    World &w = world_of(world);
    BodyInterface &bi = w.Interface();
    bool moved = false;
    for (size_t i = 0; i < count; ++i) {
        const SgBodyChange &c = changes[i];
        if (c.id == 0) continue;
        auto refuse = [&](uint32_t why) { reject(w, w.rejected_cmds, why, i); };
        const uint32_t index = w.body_slots.Find(c.id);
        if (index == kNone) { refuse(SG_REJECT_UNKNOWN_BODY); continue; }
        if (c.flags & ~(uint32_t)SG_CHANGE_ALL) { refuse(SG_REJECT_KIND); continue; }
        BodyRecord r = w.bodies[index].rec;
        if (c.flags & SG_CHANGE_MASS && r.motion == SG_MOTION_FIXED) { refuse(SG_REJECT_MASS); continue; }
        const uint32_t before = r.motion;
        if (c.flags & SG_CHANGE_MOTION) r.motion = c.motion;
        if (r.motion != before && (r.motion == SG_MOTION_FIXED || before == SG_MOTION_FIXED)) {
            refuse(has_surface(w.bodies[index].parts) ? SG_REJECT_SURFACE : SG_REJECT_MOTION);
            continue;
        }
        if (c.flags & SG_CHANGE_MASS) r.mass = c.mass;
        if (c.flags & SG_CHANGE_SURFACE) { r.friction = c.friction; r.restitution = c.restitution; }
        if (c.flags & SG_CHANGE_DAMPING) { r.linear_damping = c.linear_damping; r.angular_damping = c.angular_damping; }
        if (c.flags & SG_CHANGE_GRAVITY) r.gravity = c.gravity;
        if (c.flags & SG_CHANGE_LAYERS) { r.layer = c.layer; r.mask = c.mask; }
        if (c.flags & SG_CHANGE_GROUP) r.group = c.group;
        SgQuat rot = c.rot;
        uint32_t why = check(r);
        if (!why && c.flags & SG_CHANGE_POSE) why = !sane(c.pos) ? SG_REJECT_NOT_FINITE : !make_unit(rot) ? SG_REJECT_ROTATION : SG_REJECT_NONE;
        if (why) { refuse(why); continue; }

        // The same change every tick lets a body sleep.
        if (!same_bytes(r, w.bodies[index].rec)) {
            w.bodies[index].rec = r;
            if (r.motion != before) {
                const bool held = r.motion == SG_MOTION_KINEMATIC;
                bi.SetMotionType(BodyID(c.id), held ? EMotionType::Kinematic : EMotionType::Dynamic, EActivation::DontActivate);
                // Taken in hand it stands still. Let go, it keeps the speed it had there.
                if (held) bi.SetLinearAndAngularVelocity(BodyID(c.id), Vec3::sZero(), Vec3::sZero());
                if (r.motion == SG_MOTION_UPRIGHT) bi.SetAngularVelocity(BodyID(c.id), Vec3::sZero());
                w.bodies[index].goal.state = Goal::None;
                w.moved[index] = moved = true;
            }
            apply(w, index, w.BodyAt(index));
            wake_around(w, index);
        }
        if (c.flags & SG_CHANGE_POSE) {
            wake_around(w, index);
            bi.SetPositionAndRotation(BodyID(c.id), RVec3(vec(c.pos)), quat(rot), EActivation::Activate);
            if (r.motion == SG_MOTION_FIXED) wake_around(w, index);
            // It is not going anywhere any more.
            if (w.bodies[index].goal.state == Goal::Ahead) w.bodies[index].goal.state = Goal::Reached;
            w.moved[index] = moved = true;
        }
    }
    if (moved) forget_moved(w);
}

void sausage_jolt_set_pairs(uint64_t world, const SgPairRule *rules, size_t count) {
    World &w = world_of(world);
    for (size_t i = 0; i < count; ++i) {
        const SgPairRule &p = rules[i];
        const uint32_t a = w.body_slots.Find(p.a), b = w.body_slots.Find(p.b);
        if (a == kNone || b == kNone || a == b) {
            reject(w, w.rejected_cmds, a == b && a != kNone ? SG_REJECT_PAIR : SG_REJECT_UNKNOWN_BODY, i);
            continue;
        }
        if (!w.filters.apart.Set(a, b, !p.collide)) continue;
        for (uint32_t id : { p.a, p.b }) w.Interface().ActivateBody(BodyID(id));
    }
}

uint32_t sausage_jolt_add_joints(uint64_t world, const SgJointDesc *descs, size_t count, uint32_t *out_ids, size_t out_count) {
    World &w = world_of(world);
    uint32_t made = 0;
    for (size_t i = 0; i < std::min(count, out_count); ++i) {
        out_ids[i] = add_joint(w, descs[i], i);
        made += out_ids[i] != 0;
    }
    return made;
}

uint32_t sausage_jolt_remove_joints(uint64_t world, const uint32_t *ids, size_t count) {
    World &w = world_of(world);
    uint32_t removed = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t index = w.joint_slots.Find(ids[i]);
        if (index == kNone) {
            if (ids[i]) reject(w, w.rejected_cmds, SG_REJECT_UNKNOWN_JOINT, i);
            continue;
        }
        remove_joint(w, index);
        removed += 1;
    }
    return removed;
}

void sausage_jolt_drive_joints(uint64_t world, const SgJointDrive *drives, size_t count) {
    World &w = world_of(world);
    for (size_t i = 0; i < count; ++i) {
        SgJointDrive d = drives[i];
        if (d.id == 0) continue;
        const uint32_t index = w.joint_slots.Find(d.id);
        const uint32_t why = index == kNone ? (uint32_t)SG_REJECT_UNKNOWN_JOINT : check(w.joints[index].rec.desc.kind, d);
        if (why) { reject(w, w.rejected_cmds, why, i); continue; }
        JointEntry &j = w.joints[index];
        // The same target every tick lets a figure that holds a pose sleep.
        if (same_bytes(d, j.rec.drive)) continue;
        j.rec.drive = d;
        apply_drive(j);
        wake_joined(w, j.rec.desc);
    }
}

uint32_t sausage_jolt_capture_joints(uint64_t world, const uint32_t *ids, size_t id_count, SgJointObs *out, size_t out_count) {
    const World &w = world_of(world);
    if (id_count == 0) {
        size_t n = 0;
        for (uint32_t i = 0; i < w.joint_slots.state.size() && n < out_count; ++i)
            if (w.joint_slots.Live(i)) out[n++] = observe(w, i);
        return (uint32_t)n;
    }
    const size_t n = std::min(id_count, out_count);
    for (size_t i = 0; i < n; ++i) {
        const uint32_t index = w.joint_slots.Find(ids[i]);
        if (index != kNone) { out[i] = observe(w, index); continue; }
        out[i] = {};
        out[i].rot.w = out[i].frame.w = 1.0f;
    }
    return (uint32_t)n;
}

uint32_t sausage_jolt_capture_mass(uint64_t world, const uint32_t *ids, size_t id_count, SgMassObs *out, size_t out_count) {
    const World &w = world_of(world);
    const size_t n = std::min(id_count, out_count);
    for (size_t i = 0; i < n; ++i) {
        out[i] = {};
        const uint32_t index = w.body_slots.Find(ids[i]);
        if (index == kNone) continue;
        const Body &body = w.BodyAt(index);
        out[i].id = ids[i];
        out[i].center = from(Vec3(body.GetCenterOfMassPosition()));
        if (!body.IsDynamic()) continue;
        out[i].inv_mass = body.GetMotionProperties()->GetInverseMass();
        const Mat44 m = body.GetInverseInertia();
        out[i].inv_xx = m(0, 0); out[i].inv_yy = m(1, 1); out[i].inv_zz = m(2, 2);
        out[i].inv_xy = m(0, 1); out[i].inv_xz = m(0, 2); out[i].inv_yz = m(1, 2);
    }
    return (uint32_t)n;
}

uint32_t sausage_jolt_capture_shapes(uint64_t world, SgShapeObs *out, size_t out_count) {
    const World &w = world_of(world);
    size_t n = 0;
    for (uint32_t i = 0; i < w.body_slots.state.size(); ++i) {
        if (!w.body_slots.Live(i)) continue;
        const Body &body = w.BodyAt(i);
        const RMat44 to_world = body.GetWorldTransform();
        for (const SgShape &s : w.bodies[i].parts) {
            if (n < out_count)
                out[n] = { w.body_slots.Id(i), s.kind, w.bodies[i].rec.motion, !body.IsActive(), s.size, from(Vec3(to_world * vec(s.pos))), from(body.GetRotation() * quat(s.rot)), s.collider };
            n += 1;
        }
    }
    return (uint32_t)n;
}

uint32_t sausage_jolt_cast(uint64_t world, const SgCast *casts, size_t count, SgCastHit *out, size_t out_count) {
    World &w = world_of(world);
    uint32_t hits = 0;
    for (size_t i = 0; i < std::min(count, out_count); ++i) {
        SgCast c = casts[i];
        SgShape shape = { c.kind, c.size, {}, c.rot, 0 };
        uint32_t why = check(w, shape, true);
        if (!why && (!sane(c.from) || !sane(c.to))) why = SG_REJECT_NOT_FINITE;
        if (why) {
            reject(w, w.rejected_cmds, why, i);
            out[i] = {};
            out[i].fraction = 1.0f;
            continue;
        }
        out[i] = cast(w, c, shape);
        hits += out[i].body != 0;
    }
    return hits;
}

void sausage_jolt_step(uint64_t world, float dt) {
    World &w = world_of(world);
    if (!(dt >= 0.0f && dt <= kMost)) { reject(w, w.rejected_cmds, SG_REJECT_NOT_FINITE, 0); return; }
    if (dt > 0.0f) pursue_goals(w, dt);
    if (w.optimize) {
        w.physics.OptimizeBroadPhase();
        w.optimize = false;
    }
    w.added = 0;
    w.contacts.Begin();
    w.step_errors |= (uint32_t)w.physics.Update(dt, 1, &w.temp_allocator, &w.job_system);
    w.contacts.Solved(w.physics);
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
        const Body *found = w->body_slots.Find(raw) == kNone ? nullptr : bli.TryGetBody(bid);
        if (!found) continue;
        const Body &body = *found;
        RVec3 p = body.GetPosition();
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

uint32_t sausage_jolt_capture_overlaps(uint64_t world, SgOverlapPair *out, size_t out_count) {
    const std::vector<SgOverlapPair> &overlaps = world_of(world).contacts.Overlaps();
    size_t n = std::min(overlaps.size(), out_count);
    std::copy_n(overlaps.begin(), n, out);
    return (uint32_t)n;
}

void sausage_jolt_flush(uint64_t world, const SgBodyCmd *cmds, size_t cmd_count) {
    World &w = world_of(world);
    BodyInterface &bi = w.physics.GetBodyInterface();
    bool moved = false;
    for (size_t i = 0; i < cmd_count; ++i) {
        const SgBodyCmd &c = cmds[i];
        if (c.id == 0) continue;
        BodyID bid(c.id);
        // One bad number would spread through every body it touches.
        const bool finite = sane({ c.ix, c.iy, c.iz, c.tx, c.ty, c.tz, c.tw });
        if (!finite || w.body_slots.Find(c.id) == kNone) {
            reject(w, w.rejected_cmds, finite ? SG_REJECT_UNKNOWN_BODY : SG_REJECT_NOT_FINITE, i);
            continue;
        }
        Vec3 linear(c.ix, c.iy, c.iz), angular(c.tx, c.ty, c.tz);
        const uint32_t index = w.body_slots.Find(c.id);
        Goal &goal = w.bodies[index].goal;
        if (c.flags & CMD_MOVE_KINEMATIC) {
            SgQuat rot = { c.tx, c.ty, c.tz, c.tw };
            const bool as_is = rot.x == 0.0f && rot.y == 0.0f && rot.z == 0.0f && rot.w == 0.0f;
            const uint32_t numbers = CMD_IMPULSE | CMD_TORQUE | CMD_SET_VEL | CMD_SET_SPIN | CMD_TELEPORT;
            const uint32_t why = w.bodies[index].rec.motion != SG_MOTION_KINEMATIC ? SG_REJECT_MOTION : c.flags & numbers ? SG_REJECT_KIND : !as_is && !make_unit(rot) ? SG_REJECT_ROTATION : SG_REJECT_NONE;
            if (why) { reject(w, w.rejected_cmds, why, i); continue; }
            set_goal(w, index, { Goal::Ahead, from(linear), as_is ? from(w.BodyAt(index).GetRotation()) : rot });
            continue;
        }
        if (c.flags & CMD_TELEPORT) {
            wake_around(w, index);
            goal.state = Goal::None;
            w.moved[index] = moved = true;
            bi.SetPositionAndRotation(bid, RVec3(linear), Quat::sIdentity(), EActivation::Activate);
            bi.SetLinearAndAngularVelocity(bid, Vec3::sZero(), Vec3::sZero());
            continue;
        }
        // To Jolt a fixed sensor is one that could move, and a sleeping one is blind to who sleeps in it.
        const BodyRecord &r = w.bodies[index].rec;
        if (r.is_sensor && r.motion == SG_MOTION_FIXED) continue;
        if (c.flags & (CMD_SET_VEL | CMD_SET_SPIN) && goal.state != Goal::None) {
            // A speed of its own takes the place of the goal's, all of it.
            bi.SetLinearAndAngularVelocity(bid, Vec3::sZero(), Vec3::sZero());
            goal.state = Goal::None;
        }
        if (c.flags & CMD_SET_VEL) bi.SetLinearVelocity(bid, linear);
        if (c.flags & CMD_SET_SPIN) bi.SetAngularVelocity(bid, angular);
        if (c.flags & CMD_IMPULSE) bi.AddImpulse(bid, linear);
        if (c.flags & CMD_TORQUE) bi.AddAngularImpulse(bid, angular);
        if (c.flags & CMD_WAKE) bi.ActivateBody(bid);
        if (c.flags & CMD_SLEEP && !r.is_sensor) bi.DeactivateBody(bid);
    }
    if (moved) forget_moved(w);
}

// Bodies on no layer are found by nobody. A cast's mask does the same.
class OnALayer final : public ObjectLayerFilter {
public:
    explicit OnALayer(const World &w) : mWorld(w) {}
    bool ShouldCollide(ObjectLayer i) const override { return mWorld.filters.of[i].layer != 0; }

private:
    const World &mWorld;
};

uint32_t sausage_jolt_overlap_sphere(
    uint64_t world,
    float cx, float cy, float cz,
    float radius,
    uint32_t exclude_id,
    uint32_t *out_ids, size_t out_cap) {
    World &w = world_of(world);
    if (!sane({ cx, cy, cz, radius }) || !(radius > 0.0f)) {
        reject(w, w.rejected_cmds, radius <= 0.0f ? SG_REJECT_SIZE : SG_REJECT_NOT_FINITE, 0);
        return 0;
    }
    SphereShape sphere(radius);
    sphere.SetEmbedded();
    AllHitCollisionCollector<CollideShapeCollector> collector;
    CollideShapeSettings settings;
    settings.mBackFaceMode = EBackFaceMode::CollideWithBackFaces; // one just under the ground is near it too
    w.physics.GetNarrowPhaseQuery().CollideShape(
        &sphere, Vec3::sReplicate(1.0f), RMat44::sTranslation(RVec3(cx, cy, cz)), settings, RVec3::sZero(), collector, BroadPhaseLayerFilter(), OnALayer(w));

    // Each body once and by id: Jolt's own order depends on how its tree came to be.
    std::vector<uint32_t> ids;
    for (const CollideShapeResult &hit : collector.mHits)
        if (hit.mBodyID2.GetIndexAndSequenceNumber() != exclude_id) ids.push_back(hit.mBodyID2.GetIndexAndSequenceNumber());
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    const size_t n = std::min(ids.size(), out_cap);
    std::copy_n(ids.begin(), n, out_ids);
    return (uint32_t)n;
}

uint64_t sausage_jolt_save(uint64_t world, uint32_t light) {
    World &w = world_of(world);
    std::vector<ColliderRecord> colliders;
    std::vector<uint8_t> shapes;
    for (uint32_t i = 0; i < w.collider_slots.state.size(); ++i) {
        if (!w.collider_slots.Live(i)) continue;
        const ColliderEntry &c = w.colliders[i];
        colliders.push_back({ c.form->name, c.form->kind, c.removed, light ? 0 : write_shape(shapes, *c.form) });
        c.form->lent |= light != 0;
    }
    std::vector<GoalRecord> goals;
    const std::vector<SgContactObs> &contacts = w.contacts.Contacts();
    const std::vector<SgOverlapPair> &overlaps = w.contacts.Overlaps();
    std::vector<BodyRecord> records;
    std::vector<SgShape> parts;
    std::vector<uint32_t> pairs;
    for (uint32_t i = 0; i < w.body_slots.state.size(); ++i) {
        if (!w.body_slots.Live(i)) continue;
        records.push_back(w.bodies[i].rec);
        parts.insert(parts.end(), w.bodies[i].parts.begin(), w.bodies[i].parts.end());
        if (w.bodies[i].goal.state != Goal::None) goals.push_back({ i, w.bodies[i].goal });
        w.filters.apart.Each(i, [&](uint32_t other) { if (i < other) pairs.push_back(i << 16 | other); });
    }
    std::vector<JointRecord> joints;
    for (uint32_t i : joint_order(w)) joints.push_back(w.joints[i].rec);

    SnapshotHeader h = {
        kSnapshotMagic, kSnapshotFormat, JPH_VERSION_ID, 0,
        (uint32_t)w.body_slots.state.size(), w.body_slots.cursor, (uint32_t)records.size(), (uint32_t)parts.size(),
        (uint32_t)w.joint_slots.state.size(), w.joint_slots.cursor, (uint32_t)joints.size(), (uint32_t)pairs.size(),
        (uint32_t)contacts.size(), w.contacts.Dropped(), (uint32_t)overlaps.size(), w.contacts.DroppedOverlaps(),
        (uint32_t)w.collider_slots.state.size(), w.collider_slots.cursor, (uint32_t)colliders.size(), (uint32_t)goals.size(),
    };
    w.snapshot.clear();
    SnapshotStream out(w.snapshot);
    out.WriteBytes(&h, sizeof h);
    out.WriteAll(w.collider_slots.state);
    out.WriteAll(colliders);
    out.WriteAll(w.body_slots.state);
    out.WriteAll(records);
    out.WriteAll(parts);
    out.WriteAll(w.joint_slots.state);
    out.WriteAll(joints);
    out.WriteAll(pairs);
    out.WriteAll(goals);
    out.WriteAll(contacts);
    out.WriteAll(overlaps);
    w.physics.SaveState(out);
    out.WriteAll(shapes);
    seal(w.snapshot);
    return w.snapshot.size();
}

uint32_t sausage_jolt_make_whole(uint64_t world, const uint8_t *snapshot, size_t size, uint64_t *out_size, size_t out_count) {
    World &w = world_of(world);
    SnapshotHeader h;
    std::vector<uint32_t> slots;
    std::vector<ColliderRecord> colliders;
    if (uint32_t why = read_colliders(h, snapshot, size, slots, colliders)) return why;
    std::vector<uint8_t> shapes;
    for (ColliderRecord &r : colliders) {
        if (r.bytes) continue; // a snapshot holds all of them or none
        const colliders::FormRef form = find_form(w, r.name);
        if (!form) return SG_RESTORE_LACKS;
        r.bytes = write_shape(shapes, *form);
    }
    w.snapshot.assign(snapshot, snapshot + size);
    if (!colliders.empty()) std::memcpy(w.snapshot.data() + sizeof h + slots.size() * sizeof(uint32_t), colliders.data(), colliders.size() * sizeof(ColliderRecord));
    w.snapshot.insert(w.snapshot.end(), shapes.begin(), shapes.end());
    seal(w.snapshot);
    if (out_count) *out_size = w.snapshot.size();
    return SG_RESTORE_OK;
}

uint64_t sausage_jolt_read_save(uint64_t world, uint8_t *out, size_t out_len) {
    const std::vector<uint8_t> &s = world_of(world).snapshot;
    size_t n = std::min(s.size(), out_len);
    std::copy_n(s.begin(), n, out);
    return n;
}

uint32_t sausage_jolt_restore(uint64_t world, const uint8_t *snapshot, size_t size) {
    World &w = world_of(world);
    SnapshotHeader h;
    Slots body_slots(kMaxBodies), joint_slots(kMaxJoints), collider_slots(kMaxColliders);
    std::vector<ColliderRecord> named;
    if (uint32_t why = read_colliders(h, snapshot, size, collider_slots.state, named)) return why;
    // From here on the bytes are what `save` wrote, so nothing but a missing collider can fail.
    collider_slots.cursor = h.collider_cursor;
    collider_slots.live = h.colliders;
    std::vector<ColliderEntry> colliders(kMaxColliders);
    size_t shapes = 0;
    for (const ColliderRecord &r : named) shapes += r.bytes;
    if (shapes > size - sizeof h) return SG_RESTORE_DAMAGED;
    size_t collider = 0, at = 0;
    for (uint32_t i = 0; i < collider_slots.state.size(); ++i) {
        if (!collider_slots.Live(i)) continue;
        const ColliderRecord &r = named[collider++];
        colliders[i].removed = r.removed;
        colliders[i].form = find_form(w, r.name);
        if (!colliders[i].form && r.bytes) {
            SnapshotStream shape(snapshot + size - shapes + at, r.bytes);
            colliders[i].form = colliders::made(r.kind, r.name, Shape::sRestoreFromBinaryState(shape));
        }
        if (!colliders[i].form) return r.bytes ? SG_RESTORE_DAMAGED : SG_RESTORE_LACKS;
        at += r.bytes;
    }

    SnapshotStream in(snapshot + sizeof h, size - sizeof h);
    in.Skip(h.collider_slots * sizeof(uint32_t) + named.size() * sizeof(ColliderRecord));
    std::vector<GoalRecord> goals;
    std::vector<BodyRecord> records;
    std::vector<SgShape> parts;
    std::vector<JointRecord> joints;
    std::vector<uint32_t> pairs;
    std::vector<SgContactObs> contacts;
    std::vector<SgOverlapPair> overlaps;
    in.ReadAll(body_slots.state, h.body_slots);
    in.ReadAll(records, h.bodies);
    in.ReadAll(parts, h.parts);
    in.ReadAll(joint_slots.state, h.joint_slots);
    in.ReadAll(joints, h.joints);
    in.ReadAll(pairs, h.pairs);
    in.ReadAll(goals, h.goals);
    in.ReadAll(contacts, h.contacts);
    in.ReadAll(overlaps, h.overlaps);
    if (in.IsFailed()) return SG_RESTORE_DAMAGED;
    body_slots.cursor = h.body_cursor;
    body_slots.live = h.bodies;
    joint_slots.cursor = h.joint_cursor;
    joint_slots.live = h.joints;

    // Jolt restores how bodies move and joints pull, but not which there are.
    std::vector<BodyEntry> wanted(body_slots.state.size());
    size_t record = 0, part = 0;
    for (uint32_t i = 0; i < wanted.size(); ++i) {
        if (!body_slots.Live(i)) continue;
        wanted[i].rec = records[record++];
        wanted[i].parts.assign(parts.begin() + part, parts.begin() + part + wanted[i].rec.part_count);
        part += wanted[i].rec.part_count;
    }
    auto stays = [&](uint32_t i) {
        return w.body_slots.Live(i) && body_slots.Live(i) && w.body_slots.Id(i) == body_slots.Id(i)
            && w.bodies[i].rec.motion == wanted[i].rec.motion && w.bodies[i].rec.is_sensor == wanted[i].rec.is_sensor && w.bodies[i].rec.swept == wanted[i].rec.swept
            && w.bodies[i].parts.size() == wanted[i].parts.size()
            && !std::memcmp(w.bodies[i].parts.data(), wanted[i].parts.data(), wanted[i].parts.size() * sizeof(SgShape))
            // The same id may be another collider here.
            && std::all_of(wanted[i].parts.begin(), wanted[i].parts.end(), [&](const SgShape &s) {
                   return !s.collider || w.colliders[s.collider & 0xffffff].form->name == colliders[s.collider & 0xffffff].form->name;
               });
    };
    std::vector<uint32_t> leaving;
    for (uint32_t i = 0; i < w.body_slots.state.size(); ++i)
        if (w.body_slots.Live(i) && !stays(i)) leaving.push_back(i);

    // Joints are solved in Jolt's order, so it is all of them or none.
    const std::vector<uint32_t> order = joint_order(w);
    bool keep_joints = leaving.empty() && order.size() == joints.size();
    for (size_t i = 0; i < joints.size() && keep_joints; ++i) {
        const JointRecord &now = w.joints[order[i]].rec;
        keep_joints = now.drive.id == joints[i].drive.id && same_bytes(now.desc, joints[i].desc);
    }
    if (!keep_joints) {
        for (uint32_t i : order) {
            w.physics.RemoveConstraint(w.joints[i].made);
            w.joints[i].made = nullptr;
        }
        for (uint32_t i = 0; i < w.body_slots.state.size(); ++i) w.filters.joined.Clear(i);
    }

    std::vector<bool> stayed(wanted.size());
    for (uint32_t i = 0; i < wanted.size(); ++i) stayed[i] = stays(i);
    for (uint32_t i : leaving) drop_body(w, i);

    for (uint32_t i = 0; i < w.collider_slots.state.size(); ++i) {
        const colliders::FormRef &was = w.colliders[i].form;
        if (was && was->lent && std::none_of(named.begin(), named.end(), [&](const ColliderRecord &r) { return r.name == was->name; })) retire(w, was);
    }
    w.colliders = std::move(colliders);
    w.collider_slots = std::move(collider_slots);
    for (const SgShape &s : parts)
        if (s.collider) w.colliders[s.collider & 0xffffff].uses += 1;

    for (uint32_t index : w.goals) { w.bodies[index].goal.state = Goal::None; w.bodies[index].listed = false; }
    w.goals.clear();
    for (uint32_t i = 0; i < wanted.size(); ++i) {
        if (!body_slots.Live(i)) continue;
        const bool made = stayed[i];
        const bool changed = !made || !same_bytes(w.bodies[i].rec, wanted[i].rec);
        if (!changed) continue;
        w.bodies[i] = std::move(wanted[i]);
        if (made) apply(w, i, w.BodyAt(i));
        else make_body(w, i, BodyID(body_slots.Id(i)), RVec3::sZero(), Quat::sIdentity());
        w.optimize |= !made;
    }
    w.body_slots = std::move(body_slots);
    for (const GoalRecord &g : goals) set_goal(w, g.index, g.goal);

    for (uint32_t i = 0; i < w.body_slots.state.size(); ++i) w.filters.apart.Clear(i);
    for (uint32_t p : pairs) w.filters.apart.Set(p >> 16, p & 0xffff, true);

    for (const JointRecord &r : joints) {
        const uint32_t i = r.drive.id & 0xffffff;
        JointEntry &j = w.joints[i];
        j.rec = r;
        if (!keep_joints) {
            j.made = make_constraint(w, i);
            w.physics.AddConstraint(j.made);
            if (!r.desc.collide && r.desc.a && r.desc.b) w.filters.joined.Set(w.body_slots.Find(r.desc.a), w.body_slots.Find(r.desc.b), true);
        }
        if (r.desc.kind != SG_JOINT_FIXED) apply_drive(j);
    }
    w.joint_slots = std::move(joint_slots);

    w.physics.RestoreState(in);
    w.contacts.Restore(contacts, h.dropped_contacts, overlaps, h.dropped_overlaps);
    return in.IsFailed() ? SG_RESTORE_DAMAGED : SG_RESTORE_OK;
}

void sausage_jolt_stats(uint64_t world, SgWorldStats *out, size_t out_count) {
    if (out_count == 0) return;
    const World &w = world_of(world);
    *out = {
        w.physics.GetNumBodies(), w.physics.GetNumActiveBodies(EBodyType::RigidBody), w.physics.GetMaxBodies(),
        (uint32_t)w.contacts.Contacts().size(), w.contacts.Dropped(), w.step_errors,
        w.rejected_bodies, w.rejected_cmds, w.last_reject, w.last_reject_at,
        w.joint_slots.live, kMaxJoints, w.rejected_joints,
        (uint32_t)w.contacts.Overlaps().size(), w.contacts.DroppedOverlaps(),
        w.collider_slots.live, kMaxColliders, w.rejected_colliders,
    };
}

} // extern "C"
