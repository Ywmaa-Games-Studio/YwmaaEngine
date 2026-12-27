#include "jolt_world.h"

#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/TransformedShape.h>

// Shapes as lines. Jolt has a renderer of its own for that, but it isn't in Release builds.
namespace {

constexpr u32 CIRCLE_SEGMENTS = 24;  // a multiple of 4

class LineDrawer final : public JPH::TransformedShapeCollector {
public:
    LineDrawer(PFN_yphysics_line inLine, void* inContext) : mLine(inLine), mLineContext(inContext) {}

    void Begin(E_YPHYS_LINE_KIND inKind, const JPH::AABox& inBox) {
        mKind = inKind;
        mBox = inBox;
        Reset();
    }

    // For each shape that isn't made of others.
    void AddHit(const JPH::TransformedShape& inShape) override {
        mTransform = JPH::Mat44::sRotationTranslation(inShape.mShapeRotation, JPH::Vec3(inShape.mShapePositionCOM));
        const JPH::Shape* shape = inShape.mShape;
        switch (shape->GetSubType()) {
            case JPH::EShapeSubType::Box: Box(static_cast<const JPH::BoxShape*>(shape)->GetHalfExtent()); break;
            case JPH::EShapeSubType::Sphere: {
                const f32 radius = static_cast<const JPH::SphereShape*>(shape)->GetRadius();
                Arc(JPH::Vec3::sZero(), JPH::Vec3::sAxisX(), JPH::Vec3::sAxisZ(), radius, CIRCLE_SEGMENTS);
                Arc(JPH::Vec3::sZero(), JPH::Vec3::sAxisX(), JPH::Vec3::sAxisY(), radius, CIRCLE_SEGMENTS);
                Arc(JPH::Vec3::sZero(), JPH::Vec3::sAxisZ(), JPH::Vec3::sAxisY(), radius, CIRCLE_SEGMENTS);
                break;
            }
            case JPH::EShapeSubType::Capsule: {
                const JPH::CapsuleShape* capsule = static_cast<const JPH::CapsuleShape*>(shape);
                const JPH::Vec3 top(0.0f, capsule->GetHalfHeightOfCylinder(), 0.0f);
                Tube(top, capsule->GetRadius());
                for (const JPH::Vec3& side : { JPH::Vec3::sAxisX(), JPH::Vec3::sAxisZ() }) {
                    Arc(top, side, JPH::Vec3::sAxisY(), capsule->GetRadius(), CIRCLE_SEGMENTS / 2);
                    Arc(-top, side, -JPH::Vec3::sAxisY(), capsule->GetRadius(), CIRCLE_SEGMENTS / 2);
                }
                break;
            }
            case JPH::EShapeSubType::Cylinder: {
                const JPH::CylinderShape* cylinder = static_cast<const JPH::CylinderShape*>(shape);
                Tube(JPH::Vec3(0.0f, cylinder->GetHalfHeight(), 0.0f), cylinder->GetRadius());
                break;
            }
            case JPH::EShapeSubType::ConvexHull: Hull(static_cast<const JPH::ConvexHullShape*>(shape)); break;
            default: Triangles(inShape); break;
        }
    }

private:
    void Line(JPH::Vec3Arg inFrom, JPH::Vec3Arg inTo) { mLine(mLineContext, from_jolt(mTransform * inFrom), from_jolt(mTransform * inTo), mKind); }

    void Box(JPH::Vec3Arg inHalf) {
        for (u32 axis = 0; axis < 3; ++axis) {
            for (u32 corner = 0; corner < 4; ++corner) {
                JPH::Vec3 from = inHalf;
                if (corner & 1U) from.SetComponent((axis + 1) % 3, -inHalf[(axis + 1) % 3]);
                if (corner & 2U) from.SetComponent((axis + 2) % 3, -inHalf[(axis + 2) % 3]);
                JPH::Vec3 to = from;
                to.SetComponent(axis, -inHalf[axis]);
                Line(from, to);
            }
        }
    }

    // From the first side over the second one, all around with CIRCLE_SEGMENTS.
    void Arc(JPH::Vec3Arg inCenter, JPH::Vec3Arg inSide1, JPH::Vec3Arg inSide2, f32 inRadius, u32 inSegments) {
        JPH::Vec3 from = inCenter + inSide1 * inRadius;
        for (u32 i = 1; i <= inSegments; ++i) {
            const f32 angle = (f32)i * (2.0f * JPH::JPH_PI / (f32)CIRCLE_SEGMENTS);
            const JPH::Vec3 to = inCenter + (inSide1 * JPH::Cos(angle) + inSide2 * JPH::Sin(angle)) * inRadius;
            Line(from, to);
            from = to;
        }
    }

    void Tube(JPH::Vec3Arg inTop, f32 inRadius) {
        Arc(inTop, JPH::Vec3::sAxisX(), JPH::Vec3::sAxisZ(), inRadius, CIRCLE_SEGMENTS);
        Arc(-inTop, JPH::Vec3::sAxisX(), JPH::Vec3::sAxisZ(), inRadius, CIRCLE_SEGMENTS);
        for (const JPH::Vec3& side : { JPH::Vec3::sAxisX(), -JPH::Vec3::sAxisX(), JPH::Vec3::sAxisZ(), -JPH::Vec3::sAxisZ() }) {
            Line(side * inRadius + inTop, side * inRadius - inTop);
        }
    }

    // Two faces share each edge, in opposite directions.
    void Hull(const JPH::ConvexHullShape* inHull) {
        JPH::uint corners[JPH::ConvexHullShape::cMaxPointsInHull];
        for (JPH::uint face = 0; face < inHull->GetNumFaces(); ++face) {
            const JPH::uint count = inHull->GetFaceVertices(face, JPH::ConvexHullShape::cMaxPointsInHull, corners);
            for (JPH::uint i = 0; i < count; ++i) {
                const JPH::uint from = corners[i], to = corners[(i + 1) % count];
                if (from < to) Line(inHull->GetPoint(from), inHull->GetPoint(to));
            }
        }
    }

    void Triangles(const JPH::TransformedShape& inShape) {
        constexpr int cMaxTriangles = 64;
        static_assert(cMaxTriangles >= JPH::Shape::cGetTrianglesMinTrianglesRequested);
        JPH::Shape::GetTrianglesContext context;
        JPH::Float3 corners[cMaxTriangles * 3];
        mTransform = JPH::Mat44::sIdentity();  // these are in the world already
        inShape.mShape->GetTrianglesStart(context, mBox, JPH::Vec3(inShape.mShapePositionCOM), inShape.mShapeRotation, inShape.GetShapeScale());
        for (int count; (count = inShape.mShape->GetTrianglesNext(context, cMaxTriangles, corners)) > 0;) {
            for (int i = 0; i < count; ++i) {
                const JPH::Vec3 a(corners[i * 3]), b(corners[i * 3 + 1]), c(corners[i * 3 + 2]);
                // Jolt only leaves out groups of triangles.
                if (!mBox.Overlaps(JPH::AABox::sFromTwoPoints(JPH::Vec3::sMin(a, JPH::Vec3::sMin(b, c)), JPH::Vec3::sMax(a, JPH::Vec3::sMax(b, c))))) continue;
                Line(a, b);
                Line(b, c);
                Line(c, a);
            }
        }
    }

    PFN_yphysics_line mLine;
    void* mLineContext;
    E_YPHYS_LINE_KIND mKind = YPHYS_LINE_KIND_STATIC;
    JPH::AABox mBox;
    JPH::Mat44 mTransform = JPH::Mat44::sIdentity();
};

E_YPHYS_LINE_KIND kind_get(const JPH::Body& body) {
    if (body.IsSensor()) return YPHYS_LINE_KIND_SENSOR;
    if (body.IsStatic()) return YPHYS_LINE_KIND_STATIC;
    if (body.IsKinematic()) return YPHYS_LINE_KIND_KINEMATIC;
    return body.IsActive() ? YPHYS_LINE_KIND_AWAKE : YPHYS_LINE_KIND_ASLEEP;
}

}  // namespace

static void lines_get(void* memory, const Extents3D* box, PFN_yphysics_line line, void* context) {
    World* world = static_cast<World*>(memory);
    LineDrawer drawer(line, context);
    for (const BodySlot& slot : world->bodies) {
        if (!(slot.generation & 1U)) continue;
        // Copied, so that the caller's function doesn't run while the body is locked.
        JPH::TransformedShape shape;
        E_YPHYS_LINE_KIND kind;
        {
            JPH::BodyLockRead lock(world->system.GetBodyLockInterface(), slot.id);
            if (!lock.Succeeded()) continue;
            shape = lock.GetBody().GetTransformedShape();
            kind = kind_get(lock.GetBody());
        }
        JPH::AABox bounds = shape.GetWorldSpaceBounds();
        if (box) {
            const JPH::AABox wanted(to_jolt(box->min), to_jolt(box->max));
            if (!bounds.Overlaps(wanted)) continue;
            bounds = wanted;
        }
        drawer.Begin(kind, bounds);
        shape.CollectTransformedShapes(bounds, drawer);
    }
}

static void shape_lines_get(void* memory, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, const Extents3D* box, PFN_yphysics_line line, void* context) {
    const ShapeSlot* slot = shape_find(static_cast<World*>(memory), shape);
    if (!slot) return;
    const JPH::Quat turned = to_jolt(rotation);
    const JPH::TransformedShape placed(JPH::RVec3(to_jolt(position) + turned * slot->shape->GetCenterOfMass()), turned, slot->shape, JPH::BodyID());
    JPH::AABox bounds = placed.GetWorldSpaceBounds();
    if (box) {
        const JPH::AABox wanted(to_jolt(box->min), to_jolt(box->max));
        if (!bounds.Overlaps(wanted)) return;
        bounds = wanted;
    }
    LineDrawer drawer(line, context);
    drawer.Begin(YPHYS_LINE_KIND_STATIC, bounds);
    placed.CollectTransformedShapes(bounds, drawer);
}

void lines_register(YPHYSICS_PLUGIN* plugin) {
    plugin->shape_lines_get = shape_lines_get;
    plugin->lines_get = lines_get;
}
