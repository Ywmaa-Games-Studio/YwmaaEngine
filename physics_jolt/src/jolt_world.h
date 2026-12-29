#pragma once
// What the files of this library share: a physics world, and how the engine's types become Jolt's.

#include "jolt_runtime.h"

#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/Mutex.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <atomic>

extern "C" {
#include "core/logger.h"
#include "physics/yphysics_types.h"
}

constexpr JPH::BroadPhaseLayer::Type BROAD_PHASE_STATIC = 0;
constexpr JPH::BroadPhaseLayer::Type BROAD_PHASE_MOVING = 1;
constexpr JPH::uint BROAD_PHASE_COUNT = 2;

// Jolt has 16 bits per body for its layer, but ours have a layer and a mask of 32 bits each. So these 16 bits are a
// place in this table of all the pairs in use, usually only a few, and the lowest one tells whether the body can move.
// The table only changes between steps.
class LayerTable {
public:
    static constexpr u32 cMaxPairs = 0x7FFF;  // the last value of all is Jolt's invalid layer

    enum Kind : u32 {
        cBody = 0,
        cSensor = 1,            // no other sensors, and nothing static
        cSensorWithStatic = 2,  // no other sensors
        cGhost = 3,             // only for sensors: a character that nobody else notices
    };
    static bool sIsSensor(Kind inKind) { return inKind == cSensor || inKind == cSensorWithStatic; }

    // False if there are too many different ones.
    bool Acquire(u32 inLayer, u32 inMask, bool inIsMoving, Kind inKind, JPH::ObjectLayer& outLayer);
    void Release(JPH::ObjectLayer inLayer);

    static bool sIsMoving(JPH::ObjectLayer inLayer) { return (inLayer & 1U) != 0; }
    u32 GetLayer(JPH::ObjectLayer inLayer) const { return mPairs[inLayer >> 1].layer; }
    Kind GetKind(JPH::ObjectLayer inLayer) const { return mPairs[inLayer >> 1].kind; }
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::ObjectLayer inLayer2) const {
        const Pair& pair1 = mPairs[inLayer1 >> 1];
        const Pair& pair2 = mPairs[inLayer2 >> 1];
        // At most one of the two is a sensor, and it only sees static ones if it wants to.
        if (sIsSensor(pair1.kind) && sIsSensor(pair2.kind)) return false;
        if ((pair1.kind == cGhost && !sIsSensor(pair2.kind)) || (pair2.kind == cGhost && !sIsSensor(pair1.kind))) return false;
        if ((pair1.kind == cSensor && !sIsMoving(inLayer2)) || (pair2.kind == cSensor && !sIsMoving(inLayer1))) return false;
        return (sIsMoving(inLayer1) || sIsMoving(inLayer2)) && (pair1.layer & pair2.mask) != 0 && (pair2.layer & pair1.mask) != 0;
    }

private:
    struct Pair {
        u32 layer;
        u32 mask;
        Kind kind;
        u32 body_count;  // 0 if the place is free
    };
    JPH::Array<Pair> mPairs;
};

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return BROAD_PHASE_COUNT; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        return JPH::BroadPhaseLayer(LayerTable::sIsMoving(inLayer) ? BROAD_PHASE_MOVING : BROAD_PHASE_STATIC);
    }
};

class BroadPhaseFilter final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    explicit BroadPhaseFilter(const LayerTable& inTable) : mTable(inTable) {}
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
        if (inLayer2 == JPH::BroadPhaseLayer(BROAD_PHASE_MOVING)) return true;
        const LayerTable::Kind kind = mTable.GetKind(inLayer1);
        return LayerTable::sIsMoving(inLayer1) && kind != LayerTable::cSensor && kind != LayerTable::cGhost;
    }

private:
    const LayerTable& mTable;
};

class LayerFilter final : public JPH::ObjectLayerPairFilter {
public:
    explicit LayerFilter(const LayerTable& inTable) : mTable(inTable) {}
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::ObjectLayer inLayer2) const override { return mTable.ShouldCollide(inLayer1, inLayer2); }

private:
    const LayerTable& mTable;
};

// The generation is odd while the object exists.
struct BodySlot {
    JPH::BodyID id;
    u32 generation = 0;
    JPH::ObjectLayer layer = 0;
    bool reports_contacts = false;  // for sensors, too. Only changes between steps
    bool is_character = false;      // it belongs to a CharacterSlot, and only that one moves and removes it
};

// What touched in a step. Jolt calls it from its workers while all bodies are locked, so it only writes down what is needed.
class ContactList final : public JPH::ContactListener {
public:
    explicit ContactList(const JPH::Array<BodySlot>& inBodies) : mBodies(inBodies) {}

    void OnContactAdded(const JPH::Body& inBody1, const JPH::Body& inBody2, const JPH::ContactManifold& inManifold, JPH::ContactSettings& ioSettings) override;
    void OnContactPersisted(const JPH::Body& inBody1, const JPH::Body& inBody2, const JPH::ContactManifold& inManifold, JPH::ContactSettings& ioSettings) override;

    // Around a step. Finish leaves one contact per pair, in order.
    void Begin();
    void Finish();
    void Restore(const YPHYS_CONTACT* contacts, u32 count);
    const JPH::Array<YPHYS_CONTACT>& GetContacts() const { return mContacts; }

private:
    const JPH::Array<BodySlot>& mBodies;
    JPH::Array<YPHYS_CONTACT> mContacts;  // as many as fit without a lock
    std::atomic<u32> mCount { 0 };
    JPH::Mutex mMutex;
    JPH::Array<YPHYS_CONTACT> mMore;  // the others of this step. Next time there is room for them
};

struct ShapeSlot {
    JPH::ShapeRefC shape;
    u32 generation = 0;
    u32 next_free = INVALID_ID;
};

struct CharacterSlot {
    JPH::Ref<JPH::CharacterVirtual> jolt;
    u32 generation = 0;
    u32 next_free = INVALID_ID;
    JPH::ObjectLayer layer = 0;  // what it collides with. Its body can have another one
    YPHYS_CHARACTER_DESC desc = {};
    YPHYS_CHARACTER_STATE state = {};
    f32 shape_height = 0.0f;  // of the shape it has now
    f32 shape_radius = 0.0f;
};

struct World {
    // Jolt keeps references to these, so they come before the system.
    LayerTable layer_table;
    BroadPhaseLayers layers;
    BroadPhaseFilter broad_phase_filter { layer_table };
    LayerFilter layer_filter { layer_table };

    YTempAllocator scratch;
    // One of the two. The engine's jobs only if there are threads for them.
    JPH::JobSystemSingleThreaded single_threaded_jobs;
    YJobSystem* jobs = nullptr;

    JPH::Array<BodySlot> bodies;  // by the index in Jolt's own ID
    JPH::Array<ShapeSlot> shapes;
    u32 first_free_shape = INVALID_ID;
    u32 shape_count = 0;
    ContactList contacts { bodies };

    JPH::PhysicsSystem system;

    // After the system, as they take their bodies out of it when they go.
    JPH::Array<CharacterSlot> characters;
    u32 first_free_character = INVALID_ID;

    explicit World(u64 scratch_size) : scratch(scratch_size) {}
    ~World() { delete jobs; }
};

inline JPH::Vec3 to_jolt(Vector3 v) { return JPH::Vec3(v.x, v.y, v.z); }
inline JPH::Quat to_jolt(Quaternion q) {
    const JPH::Quat quat(q.x, q.y, q.z, q.w);
    return quat.LengthSq() > 1.0e-12f ? quat.Normalized() : JPH::Quat::sIdentity();
}

inline Vector3 from_jolt(JPH::Vec3Arg v) {
    Vector3 result = {};
    result.x = v.GetX();
    result.y = v.GetY();
    result.z = v.GetZ();
    return result;
}

inline Quaternion from_jolt(JPH::QuatArg q) {
    Quaternion result = {};
    result.x = q.GetX();
    result.y = q.GetY();
    result.z = q.GetZ();
    result.w = q.GetW();
    return result;
}

// Null if there is none (anymore).
BodySlot* body_find(World* world, YPHYS_BODY_HANDLE body);
ShapeSlot* shape_find(World* world, YPHYS_SHAPE_HANDLE shape);

// Their parts of the plugin's functions.
void shapes_register(YPHYSICS_PLUGIN* plugin);
void queries_register(YPHYSICS_PLUGIN* plugin);
void contacts_register(YPHYSICS_PLUGIN* plugin);
void lines_register(YPHYSICS_PLUGIN* plugin);
void characters_register(YPHYSICS_PLUGIN* plugin);
void character_shape_restore(World* world, CharacterSlot& slot, f32 height, f32 radius);
void snapshot_register(YPHYSICS_PLUGIN* plugin);
