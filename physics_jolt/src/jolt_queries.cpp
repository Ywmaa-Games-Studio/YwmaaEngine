#include "jolt_world.h"

#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/CompoundShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>

// Nothing here may allocate or change the world: several threads can ask at once.
namespace {

class QueryBroadPhaseFilter final : public JPH::BroadPhaseLayerFilter {
public:
    explicit QueryBroadPhaseFilter(const YPHYS_QUERY_FILTER* inFilter) : mFilter(inFilter) {}
    bool ShouldCollide(JPH::BroadPhaseLayer inLayer) const override {
        return inLayer == JPH::BroadPhaseLayer(BROAD_PHASE_MOVING) ? !mFilter->skip_moving : !mFilter->skip_static;
    }

private:
    const YPHYS_QUERY_FILTER* mFilter;
};

class QueryLayerFilter final : public JPH::ObjectLayerFilter {
public:
    QueryLayerFilter(const World* inWorld, const YPHYS_QUERY_FILTER* inFilter) : mWorld(inWorld), mFilter(inFilter) {}
    bool ShouldCollide(JPH::ObjectLayer inLayer) const override {
        const LayerTable::Kind kind = mWorld->layer_table.GetKind(inLayer);
        if (kind == LayerTable::cGhost || (!mFilter->hits_sensors && kind != LayerTable::cBody)) return false;
        return !mFilter->has_mask || (mWorld->layer_table.GetLayer(inLayer) & mFilter->mask) != 0;
    }

private:
    const World* mWorld;
    const YPHYS_QUERY_FILTER* mFilter;
};

class QueryBodyFilter final : public JPH::BodyFilter {
public:
    QueryBodyFilter(const World* inWorld, const YPHYS_QUERY_FILTER* inFilter) : mWorld(inWorld), mFilter(inFilter) {}
    bool ShouldCollide(const JPH::BodyID& inBodyID) const override {
        if (!mFilter->ignored) return true;
        for (u32 i = 0; i < mFilter->ignored_count; ++i) {
            const YPHYS_BODY_HANDLE body = mFilter->ignored[i];
            if (body.index == inBodyID.GetIndex() && body.generation == mWorld->bodies[body.index].generation) return false;
        }
        return true;
    }

private:
    const World* mWorld;
    const YPHYS_QUERY_FILTER* mFilter;
};

struct Filters {
    QueryBroadPhaseFilter broad_phase;
    QueryLayerFilter layer;
    QueryBodyFilter body;

    Filters(const World* world, const YPHYS_QUERY_FILTER* filter) : broad_phase(filter), layer(world, filter), body(world, filter) {}
};

// Hits are ordered by how far they are, and those at the start by how deep.
f32 hit_order(const YPHYS_HIT& hit) { return hit.fraction > 0.0f ? hit.fraction : -hit.penetration; }

// Keeps the best hits, one per body, in the caller's array. Once it is full, Jolt can skip all that is worse than the last.
template <class Base>
class HitCollector : public Base {
public:
    HitCollector(const World* inWorld, YPHYS_HIT* outHits, u32 inMaxHits) : mWorld(inWorld), mHits(outHits), mMaxHits(inMaxHits) {}

    void OnBody(const JPH::Body& inBody) override {
        mBodyIndex = inBody.GetID().GetIndex();
        mUserData = inBody.GetUserData();
    }

    u32 GetCount() const { return mCount; }

protected:
    void Insert(YPHYS_HIT inHit, const JPH::SubShapeID& inSubShape) {
        const f32 order = hit_order(inHit);
        // Triangles of a mesh and parts of a compound are hits of their own.
        for (u32 i = 0; i < mCount; ++i) {
            if (mHits[i].body.index != mBodyIndex) continue;
            if (hit_order(mHits[i]) <= order) return;
            for (u32 k = i + 1; k < mCount; ++k) mHits[k - 1] = mHits[k];
            --mCount;
            break;
        }
        u32 place = mCount;
        while (place > 0 && IsBefore(order, mHits[place - 1])) --place;
        if (place >= mMaxHits) return;
        if (mCount < mMaxHits) ++mCount;
        for (u32 k = mCount - 1; k > place; --k) mHits[k] = mHits[k - 1];

        inHit.body.index = mBodyIndex;
        inHit.body.generation = mWorld->bodies[mBodyIndex].generation;
        inHit.user_data = mUserData;
        const JPH::Shape* shape = this->GetContext()->mShape;
        if (shape->GetType() == JPH::EShapeType::Compound) {
            JPH::SubShapeID remainder;
            inHit.child = static_cast<const JPH::CompoundShape*>(shape)->GetSubShapeIndexFromID(inSubShape, remainder);
        }
        mHits[place] = inHit;
        if (mCount == mMaxHits) {
            const f32 worst = hit_order(mHits[mCount - 1]);
            if (worst < this->GetEarlyOutFraction()) this->UpdateEarlyOutFraction(worst);
        }
    }

private:
    // Equally far ones by their index, so that the order doesn't depend on Jolt's tree.
    bool IsBefore(f32 inOrder, const YPHYS_HIT& inOther) const {
        const f32 other = hit_order(inOther);
        return inOrder < other || (inOrder == other && mBodyIndex < inOther.body.index);
    }

    const World* mWorld;
    YPHYS_HIT* mHits;
    u32 mMaxHits;
    u32 mCount = 0;
    u32 mBodyIndex = 0;
    u64 mUserData = 0;
};

class RayCollector final : public HitCollector<JPH::CastRayCollector> {
public:
    RayCollector(const World* inWorld, YPHYS_HIT* outHits, u32 inMaxHits, const JPH::RRayCast& inRay, JPH::Vec3Arg inDirection, f32 inMaxDistance) :
        HitCollector(inWorld, outHits, inMaxHits), mRay(inRay), mDirection(inDirection), mMaxDistance(inMaxDistance) {}

    void AddHit(const JPH::RayCastResult& inResult) override {
        const JPH::RVec3 position = mRay.GetPointOnRay(inResult.mFraction);
        JPH::Vec3 normal = -mDirection;
        if (inResult.mFraction > 0.0f) {
            normal = GetContext()->GetWorldSpaceSurfaceNormal(inResult.mSubShapeID2, position);
            if (normal.Dot(mDirection) > 0.0f) normal = -normal;  // the back of a triangle
        }
        YPHYS_HIT hit = {};
        hit.position = from_jolt(JPH::Vec3(position));
        hit.normal = from_jolt(normal);
        hit.fraction = inResult.mFraction;
        hit.distance = inResult.mFraction * mMaxDistance;
        Insert(hit, inResult.mSubShapeID2);
    }

private:
    JPH::RRayCast mRay;
    JPH::Vec3 mDirection;
    f32 mMaxDistance;
};

// Results are relative to a place near them, as they are more accurate that way.
YPHYS_HIT hit_from_shape(const JPH::CollideShapeResult& result, JPH::RVec3Arg base, JPH::Vec3Arg fallback_normal) {
    YPHYS_HIT hit = {};
    hit.position = from_jolt(JPH::Vec3(base + result.mContactPointOn2));
    hit.normal = from_jolt((-result.mPenetrationAxis).NormalizedOr(fallback_normal));
    return hit;
}

class ShapeCastCollector final : public HitCollector<JPH::CastShapeCollector> {
public:
    ShapeCastCollector(const World* inWorld, YPHYS_HIT* outHits, u32 inMaxHits, JPH::RVec3Arg inBase, JPH::Vec3Arg inDirection, f32 inMaxDistance) :
        HitCollector(inWorld, outHits, inMaxHits), mBase(inBase), mDirection(inDirection), mMaxDistance(inMaxDistance) {}

    void AddHit(const JPH::ShapeCastResult& inResult) override {
        YPHYS_HIT hit = hit_from_shape(inResult, mBase, -mDirection);
        hit.fraction = inResult.mFraction;
        hit.distance = inResult.mFraction * mMaxDistance;
        if (!(inResult.mFraction > 0.0f)) hit.penetration = JPH::max(inResult.mPenetrationDepth, 0.0f);
        Insert(hit, inResult.mSubShapeID2);
    }

private:
    JPH::RVec3 mBase;
    JPH::Vec3 mDirection;
    f32 mMaxDistance;
};

class OverlapCollector final : public HitCollector<JPH::CollideShapeCollector> {
public:
    OverlapCollector(const World* inWorld, YPHYS_HIT* outHits, u32 inMaxHits, JPH::RVec3Arg inBase) : HitCollector(inWorld, outHits, inMaxHits), mBase(inBase) {}

    void AddHit(const JPH::CollideShapeResult& inResult) override {
        YPHYS_HIT hit = hit_from_shape(inResult, mBase, JPH::Vec3::sAxisY());
        hit.penetration = JPH::max(inResult.mPenetrationDepth, 0.0f);
        Insert(hit, inResult.mSubShapeID2);
    }

private:
    JPH::RVec3 mBase;
};

// Jolt can't move a mesh against others.
const JPH::Shape* query_shape_find(World* world, YPHYS_SHAPE_HANDLE shape) {
    const ShapeSlot* slot = shape_find(world, shape);
    if (!slot) {
        PRINT_ERROR("Can't look for what a shape touches: it doesn't exist.");
        return nullptr;
    }
    if (slot->shape->MustBeStatic()) {
        PRINT_ERROR("Can't look for what a shape touches: it has a mesh in it.");
        return nullptr;
    }
    return slot->shape;
}

JPH::EBackFaceMode back_faces(const YPHYS_QUERY_FILTER* filter) {
    return filter->hits_back_faces ? JPH::EBackFaceMode::CollideWithBackFaces : JPH::EBackFaceMode::IgnoreBackFaces;
}

}  // namespace

static u32 ray_cast(void* memory, Vector3 origin, Vector3 direction, f32 max_distance, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits) {
    World* world = static_cast<World*>(memory);
    const Filters filters(world, filter);
    const JPH::RRayCast ray { JPH::RVec3(to_jolt(origin)), to_jolt(direction) * max_distance };
    JPH::RayCastSettings settings;
    settings.mBackFaceModeTriangles = back_faces(filter);
    RayCollector collector(world, out_hits, max_hits, ray, to_jolt(direction), max_distance);
    world->system.GetNarrowPhaseQuery().CastRay(ray, settings, collector, filters.broad_phase, filters.layer, filters.body);
    return collector.GetCount();
}

static u32 shape_cast(void* memory, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, Vector3 direction, f32 max_distance, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits) {
    World* world = static_cast<World*>(memory);
    const JPH::Shape* jolt_shape = query_shape_find(world, shape);
    if (!jolt_shape) return 0;
    const Filters filters(world, filter);
    const JPH::RVec3 base(to_jolt(position));
    const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(jolt_shape, JPH::Vec3::sOne(), JPH::RMat44::sRotationTranslation(to_jolt(rotation), base), to_jolt(direction) * max_distance);
    JPH::ShapeCastSettings settings;
    settings.mBackFaceModeTriangles = back_faces(filter);
    // Also what it is inside of at the start and moves out of.
    settings.mBackFaceModeConvex = JPH::EBackFaceMode::CollideWithBackFaces;
    settings.mReturnDeepestPoint = true;
    ShapeCastCollector collector(world, out_hits, max_hits, base, to_jolt(direction), max_distance);
    world->system.GetNarrowPhaseQuery().CastShape(cast, settings, base, collector, filters.broad_phase, filters.layer, filters.body);
    return collector.GetCount();
}

static u32 overlap(void* memory, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits) {
    World* world = static_cast<World*>(memory);
    const JPH::Shape* jolt_shape = query_shape_find(world, shape);
    if (!jolt_shape) return 0;
    const Filters filters(world, filter);
    const JPH::RVec3 base(to_jolt(position));
    const JPH::RMat44 transform = JPH::RMat44::sRotationTranslation(to_jolt(rotation), base).PreTranslated(jolt_shape->GetCenterOfMass());
    JPH::CollideShapeSettings settings;
    settings.mBackFaceMode = back_faces(filter);
    OverlapCollector collector(world, out_hits, max_hits, base);
    world->system.GetNarrowPhaseQuery().CollideShape(jolt_shape, JPH::Vec3::sOne(), transform, settings, base, collector, filters.broad_phase, filters.layer, filters.body);
    return collector.GetCount();
}

void queries_register(YPHYSICS_PLUGIN* plugin) {
    plugin->ray_cast = ray_cast;
    plugin->shape_cast = shape_cast;
    plugin->overlap = overlap;
}
