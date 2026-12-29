#include "jolt_world.h"

#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>

// Jolt's CharacterVirtual does the collisions. What is added here: velocities relative to the ground, steady speed on slopes,
// staying on moving ground, and that everything it remembers is in YPHYS_CHARACTER_STATE, so that moves can be replayed.
namespace {

constexpr f32 PADDING = 0.02f;  // Jolt keeps this distance from everything. The shape is smaller by it, so that the sizes are right
constexpr f32 MIN_RADIUS = 0.05f;
constexpr f32 MIN_SLOPE_LIMIT = 0.02f;  // Jolt takes less as "no limit"
constexpr f32 MIN_STICK_DISTANCE = 0.1f;
constexpr f32 RISING_SPEED = 0.001f;

// The same layers and masks as for bodies, but without sensors, and without characters that aren't solid.
class CharacterLayerFilter final : public JPH::ObjectLayerFilter {
public:
    CharacterLayerFilter(const LayerTable& inTable, JPH::ObjectLayer inLayer) : mTable(inTable), mLayer(inLayer) {}
    bool ShouldCollide(JPH::ObjectLayer inLayer) const override {
        return mTable.GetKind(inLayer) == LayerTable::cBody && mTable.ShouldCollide(mLayer, inLayer);
    }

private:
    const LayerTable& mTable;
    JPH::ObjectLayer mLayer;
};

class CharacterBodyFilter final : public JPH::BodyFilter {
public:
    CharacterBodyFilter(const World* inWorld, const YPHYS_BODY_HANDLE* inIgnored, u32 inCount, const YPHYS_BODY_HANDLE* inGround)
        : mWorld(inWorld), mIgnored(inIgnored), mCount(inIgnored ? inCount : 0), mGround(inGround) {}
    bool ShouldCollide(const JPH::BodyID& inBodyID) const override {
        if (mGround && mGround->index == inBodyID.GetIndex()) return false;
        for (u32 i = 0; i < mCount; ++i) {
            if (mIgnored[i].index == inBodyID.GetIndex() && mIgnored[i].generation == mWorld->bodies[mIgnored[i].index].generation) return false;
        }
        return true;
    }

private:
    const World* mWorld;
    const YPHYS_BODY_HANDLE* mIgnored;
    u32 mCount;
    const YPHYS_BODY_HANDLE* mGround;
};

// Only for those that don't push, so that what they touch can sleep, and nothing lies on one that isn't solid.
class NoPushListener final : public JPH::CharacterContactListener {
public:
    void OnContactAdded(const JPH::CharacterVirtual*, const JPH::CharacterContact&, JPH::CharacterContactSettings& ioSettings) override { ioSettings.mCanReceiveImpulses = false; }
    void OnContactPersisted(const JPH::CharacterVirtual*, const JPH::CharacterContact&, JPH::CharacterContactSettings& ioSettings) override { ioSettings.mCanReceiveImpulses = false; }
};
NoPushListener no_push_listener;

struct Filters {
    JPH::BroadPhaseLayerFilter broad_phase;
    CharacterLayerFilter layer;
    CharacterBodyFilter body;
    JPH::ShapeFilter shape;

    Filters(const World* world, const CharacterSlot& slot, const YPHYS_BODY_HANDLE* ignored = nullptr, u32 ignored_count = 0, const YPHYS_BODY_HANDLE* ground = nullptr)
        : layer(world->layer_table, slot.layer), body(world, ignored, ignored_count, ground) {}
};

CharacterSlot* character_find(World* world, YPHYS_CHARACTER_HANDLE character) {
    if (character.index >= world->characters.size() || !(character.generation & 1U)) return nullptr;
    CharacterSlot& slot = world->characters[character.index];
    return slot.generation == character.generation ? &slot : nullptr;
}

JPH::Vec3 up_get(const YPHYS_CHARACTER_DESC& desc) {
    return to_jolt(desc.up).NormalizedOr(JPH::Vec3::sAxisY());
}

f32 radius_get(const YPHYS_CHARACTER_DESC& desc) { return JPH::max(desc.radius, MIN_RADIUS); }
f32 height_get(const YPHYS_CHARACTER_DESC& desc) { return JPH::max(desc.height, radius_get(desc) * 2.0f); }

// Its lowest point is at 0. Jolt lifts it by the padding.
JPH::RefConst<JPH::Shape> shape_make(f32 height, f32 radius) {
    const f32 half_height = JPH::max(height * 0.5f - radius, 0.001f);
    const f32 inner_radius = radius - PADDING;
    return new JPH::RotatedTranslatedShape(JPH::Vec3(0.0f, half_height + inner_radius, 0.0f), JPH::Quat::sIdentity(), new JPH::CapsuleShape(half_height, inner_radius));
}

// Smaller at once, larger only if there is room.
void shape_update(World* world, CharacterSlot& slot, const Filters& filters) {
    const f32 height = height_get(slot.desc), radius = radius_get(slot.desc);
    if (height == slot.shape_height && radius == slot.shape_radius) return;
    const bool is_smaller = height <= slot.shape_height && radius <= slot.shape_radius;
    const JPH::RefConst<JPH::Shape> shape = shape_make(height, radius);
    const f32 allowed_depth = is_smaller ? FLT_MAX : PADDING;
    if (!slot.jolt->SetShape(shape, allowed_depth, filters.broad_phase, filters.layer, filters.body, filters.shape, world->scratch)) return;
    slot.jolt->SetInnerBodyShape(shape);
    slot.shape_height = height;
    slot.shape_radius = radius;
}

bool layers_acquire(World* world, const YPHYS_CHARACTER_DESC& desc, JPH::ObjectLayer& out_layer, JPH::ObjectLayer& out_body_layer) {
    const u32 layer = desc.has_layers ? desc.layer : 1U, mask = desc.has_layers ? desc.mask : ~0U;
    if (!world->layer_table.Acquire(layer, mask, true, LayerTable::cBody, out_layer)) return false;
    if (world->layer_table.Acquire(layer, mask, true, desc.is_solid ? LayerTable::cBody : LayerTable::cGhost, out_body_layer)) return true;
    world->layer_table.Release(out_layer);
    return false;
}

void settings_apply(CharacterSlot& slot) {
    slot.jolt->SetMass(slot.desc.mass);
    slot.jolt->SetMaxStrength(slot.desc.push_force);
    slot.jolt->SetListener(slot.desc.push_force > 0.0f && slot.desc.is_solid ? nullptr : &no_push_listener);
}

// How fast the ground is where the character stands, so that it goes exactly along with ground that turns. False if it is gone.
bool ground_velocity_get(World* world, const CharacterSlot& slot, f32 dt, JPH::Vec3& out_velocity, f32& out_turn) {
    out_velocity = JPH::Vec3::sZero();
    out_turn = 0.0f;
    const BodySlot* ground = body_find(world, slot.state.ground);
    if (!ground) return false;
    // Another character isn't a vehicle.
    if (ground->is_character || !LayerTable::sIsMoving(ground->layer)) return true;
    JPH::BodyLockRead lock(world->system.GetBodyLockInterface(), ground->id);
    if (!lock.Succeeded()) return false;
    const JPH::Body& body = lock.GetBody();
    out_velocity = body.GetLinearVelocity();
    const JPH::Vec3 angular = body.GetAngularVelocity();
    const f32 speed = angular.Length();
    if (speed < 1.0e-6f) return true;
    const JPH::Vec3 arm = JPH::Vec3(slot.jolt->GetPosition() - body.GetCenterOfMassPosition());
    out_velocity += (JPH::Quat::sRotation(angular / speed, speed * dt) * arm - arm) / dt;
    out_turn = angular.Dot(slot.jolt->GetUp()) * dt;
    return true;
}

// The round end of the capsule touches the edge of a step as if it was a steep slope. But if there is flat ground right behind
// the edge, it can stand there.
bool is_edge(const World* world, const JPH::CharacterVirtual& character, const Filters& filters, const JPH::CharacterContact& contact) {
    const JPH::Vec3 up = character.GetUp();
    const f32 height = contact.mContactNormal.Dot(up);
    if (height < 0.05f) return false;
    const JPH::Vec3 behind = (height * up - contact.mContactNormal).NormalizedOr(JPH::Vec3::sZero());
    const JPH::RRayCast ray(contact.mPosition + behind * 0.02f + up * 0.03f, up * -0.06f);
    JPH::RayCastResult hit;
    if (!world->system.GetNarrowPhaseQuery().CastRay(ray, hit, filters.broad_phase, filters.layer, filters.body) || hit.mFraction <= 0.0f) return false;
    JPH::BodyLockRead lock(world->system.GetBodyLockInterface(), hit.mBodyID);
    return lock.Succeeded() && !character.IsSlopeTooSteep(lock.GetBody().GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, ray.GetPointOnRay(hit.mFraction)));
}

bool is_colliding(const JPH::CharacterContact& contact) { return contact.mHadCollision && !contact.mWasDiscarded && !contact.mIsSensorB; }

bool stands_on_edge(const World* world, const JPH::CharacterVirtual& character, const Filters& filters) {
    for (const JPH::CharacterContact& contact : character.GetActiveContacts()) {
        if (is_colliding(contact) && character.IsSlopeTooSteep(contact.mSurfaceNormal) && is_edge(world, character, filters, contact)) return true;
    }
    return false;
}

// Takes what goes into walls and ceilings out of a velocity that is relative to `base`.
JPH::Vec3 velocity_clip(const World* world, const JPH::CharacterVirtual& character, const Filters& filters, JPH::Vec3 velocity, JPH::Vec3Arg base, bool is_floating, bool is_on_ground) {
    const JPH::Vec3 up = character.GetUp();
    for (const JPH::CharacterContact& contact : character.GetActiveContacts()) {
        if (!is_colliding(contact)) continue;
        JPH::Vec3 normal = contact.mContactNormal;
        if (!is_floating) {
            if (!character.IsSlopeTooSteep(contact.mSurfaceNormal)) continue;
            // A ceiling stops a jump. A wall and a steep slope only stop what goes along the ground.
            const f32 height = normal.Dot(up);
            if (is_on_ground || height > -0.05f) normal = (normal - height * up).NormalizedOr(JPH::Vec3::sZero());
        }
        const f32 into = (velocity + base - contact.mLinearVelocity).Dot(normal);
        if (into < 0.0f && (is_floating || !is_edge(world, character, filters, contact))) velocity -= into * normal;
    }
    return velocity;
}

void ground_store(World* world, CharacterSlot& slot) {
    const JPH::CharacterVirtual& character = *slot.jolt;
    YPHYS_CHARACTER_STATE& state = slot.state;
    state.ground = {};
    state.ground_user_data = 0;
    state.ground_position = state.ground_normal = state.ground_velocity = {};
    if ((!state.is_on_ground && !state.is_sliding) || character.GetGroundBodyID().IsInvalid()) return;
    JPH::BodyID body = character.GetGroundBodyID();
    JPH::Vec3 position = JPH::Vec3(character.GetGroundPosition()), normal = character.GetGroundNormal();
    // Jolt's normal is the average of all that it touches. At the foot of a steep slope it would walk up into the air with that.
    if (state.is_on_ground) {
        f32 flattest = -1.0f;
        for (const JPH::CharacterContact& contact : character.GetActiveContacts()) {
            if (!is_colliding(contact) || character.IsSlopeTooSteep(contact.mSurfaceNormal)) continue;
            const f32 height = contact.mSurfaceNormal.Dot(character.GetUp()) + (contact.mBodyB == character.GetGroundBodyID() ? 0.0001f : 0.0f);
            if (height <= flattest) continue;
            flattest = height;
            body = contact.mBodyB;
            position = JPH::Vec3(contact.mPosition);
            normal = contact.mSurfaceNormal;
        }
    }
    state.ground.index = body.GetIndex();
    state.ground.generation = world->bodies[state.ground.index].generation;
    state.ground_user_data = world->system.GetBodyInterface().GetUserData(body);
    state.ground_position = from_jolt(position);
    state.ground_normal = from_jolt(normal);
}

}  // namespace

static void character_free(World* world, CharacterSlot& slot, u32 index) {
    const JPH::BodyID body = slot.jolt->GetInnerBodyID();
    if (!body.IsInvalid()) {
        BodySlot& body_slot = world->bodies[body.GetIndex()];
        world->layer_table.Release(body_slot.layer);
        body_slot.id = JPH::BodyID();
        body_slot.is_character = false;
        ++body_slot.generation;
    }
    world->layer_table.Release(slot.layer);
    slot.jolt = nullptr;  // removes the body
    ++slot.generation;
    slot.next_free = world->first_free_character;
    world->first_free_character = index;
}

static b8 character_create(void* memory, const YPHYS_CHARACTER_DESC* desc, YPHYS_CHARACTER_HANDLE* out_character) {
    World* world = static_cast<World*>(memory);
    JPH::ObjectLayer layer, body_layer;
    if (!layers_acquire(world, *desc, layer, body_layer)) {
        PRINT_ERROR("Can't create a character: the world has %u different pairs of layer and mask already.", LayerTable::cMaxPairs);
        return false;
    }
    if (world->first_free_character == INVALID_ID) {
        world->first_free_character = (u32)world->characters.size();
        world->characters.emplace_back();
    }
    const u32 index = world->first_free_character;
    CharacterSlot& slot = world->characters[index];
    world->first_free_character = slot.next_free;
    slot.next_free = INVALID_ID;
    slot.layer = layer;
    slot.desc = *desc;
    slot.state = {};
    slot.state.position = desc->position;
    slot.shape_height = height_get(*desc);
    slot.shape_radius = radius_get(*desc);

    JPH::CharacterVirtualSettings settings;
    settings.mID = JPH::CharacterID(index);
    settings.mUp = up_get(*desc);
    settings.mShape = shape_make(slot.shape_height, slot.shape_radius);
    settings.mInnerBodyShape = settings.mShape;
    settings.mInnerBodyLayer = body_layer;
    settings.mCharacterPadding = PADDING;
    settings.mBackFaceMode = JPH::EBackFaceMode::IgnoreBackFaces;  // as for bodies
    settings.mEnhancedInternalEdgeRemoval = true;                  // no stumbling over the edges between triangles
    slot.jolt = new JPH::CharacterVirtual(&settings, JPH::RVec3(to_jolt(desc->position)), JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), settings.mUp), desc->user_data, &world->system);
    settings_apply(slot);
    ++slot.generation;
    const JPH::BodyID body = slot.jolt->GetInnerBodyID();
    if (body.IsInvalid()) {
        world->layer_table.Release(body_layer);
        character_free(world, slot, index);
        PRINT_ERROR("Can't create a character: the world has %u bodies already.", world->system.GetNumBodies());
        return false;
    }
    world->system.GetBodyInterface().SetFriction(body, 0.0f);
    BodySlot& body_slot = world->bodies[body.GetIndex()];
    body_slot.id = body;
    body_slot.layer = body_layer;
    body_slot.reports_contacts = false;
    body_slot.is_character = true;
    ++body_slot.generation;
    out_character->index = index;
    out_character->generation = slot.generation;
    return true;
}

static b8 character_destroy(void* memory, YPHYS_CHARACTER_HANDLE character) {
    World* world = static_cast<World*>(memory);
    CharacterSlot* slot = character_find(world, character);
    if (!slot) return false;
    // Something may lie on it.
    JPH::AABox bounds = world->system.GetBodyInterface().GetTransformedShape(slot->jolt->GetInnerBodyID()).GetWorldSpaceBounds();
    bounds.ExpandBy(JPH::Vec3::sReplicate(0.05f));
    if (slot->desc.is_solid) world->system.GetBodyInterface().ActivateBodiesInAABox(bounds, {}, {});
    character_free(world, *slot, character.index);
    return true;
}

static b8 character_is_valid(void* memory, YPHYS_CHARACTER_HANDLE character) {
    return character_find(static_cast<World*>(memory), character) != nullptr;
}

static b8 character_settings_set(void* memory, YPHYS_CHARACTER_HANDLE character, const YPHYS_CHARACTER_DESC* desc) {
    World* world = static_cast<World*>(memory);
    CharacterSlot* slot = character_find(world, character);
    if (!slot) return false;
    JPH::ObjectLayer layer, body_layer;
    if (!layers_acquire(world, *desc, layer, body_layer)) return false;
    BodySlot& body = world->bodies[slot->jolt->GetInnerBodyID().GetIndex()];
    if (body.layer != body_layer) world->system.GetBodyInterface().SetObjectLayer(body.id, body_layer);
    world->layer_table.Release(slot->layer);
    world->layer_table.Release(body.layer);
    slot->layer = layer;
    body.layer = body_layer;

    const u64 user_data = slot->desc.user_data;
    slot->desc = *desc;
    slot->desc.user_data = user_data;
    settings_apply(*slot);
    const JPH::Vec3 up = up_get(*desc);
    if (up != slot->jolt->GetUp()) {
        slot->jolt->SetUp(up);
        slot->jolt->SetRotation(JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), up));
        slot->state.is_on_ground = false;  // the next move finds out
    }
    return true;
}

static b8 character_position_set(void* memory, YPHYS_CHARACTER_HANDLE character, Vector3 position) {
    World* world = static_cast<World*>(memory);
    CharacterSlot* slot = character_find(world, character);
    if (!slot) return false;
    slot->jolt->SetPosition(JPH::RVec3(to_jolt(position)));
    slot->state.position = position;
    slot->state.carried_velocity = {};
    slot->state.turn = 0.0f;
    slot->state.is_on_ground = slot->state.is_sliding = false;
    ground_store(world, *slot);
    return true;
}

static b8 character_move(void* memory, YPHYS_CHARACTER_HANDLE handle, const YPHYS_CHARACTER_MOVE* move, f32 dt) {
    World* world = static_cast<World*>(memory);
    CharacterSlot* slot = character_find(world, handle);
    if (!slot) return false;
    JPH::CharacterVirtual& character = *slot->jolt;
    YPHYS_CHARACTER_STATE& state = slot->state;
    const Filters filters(world, *slot, move->ignored, move->ignored_count);
    const JPH::Vec3 up = character.GetUp();
    const JPH::Vec3 gravity = to_jolt(move->gravity);
    character.SetMaxSlopeAngle(move->is_floating ? 0.0f : JPH::max(slot->desc.slope_limit, MIN_SLOPE_LIMIT));
    shape_update(world, *slot, filters);

    //START How fast it wants to go
    JPH::Vec3 velocity = to_jolt(move->velocity);
    JPH::Vec3 base = to_jolt(state.carried_velocity);
    f32 turn = 0.0f;
    const JPH::Vec3 ground_normal = to_jolt(state.ground_normal);
    const bool is_rising = velocity.Dot(up) > RISING_SPEED;
    const bool was_on_ground = state.is_on_ground && !move->is_floating;
    const bool is_walking = was_on_ground && !is_rising;
    if (was_on_ground) ground_velocity_get(world, *slot, dt, base, turn);
    if (move->is_floating) {
        velocity += base;  // it keeps the speed of what it jumped from
        base = JPH::Vec3::sZero();
        turn = 0.0f;
    } else if (is_walking) {
        velocity -= velocity.Dot(up) * up;
    } else {
        velocity += gravity * dt;
        turn = 0.0f;
    }
    JPH::Vec3 total = base + velocity;
    // Along the slope, and as fast across the map as on flat ground.
    if (is_walking && !character.IsSlopeTooSteep(ground_normal)) total -= up * (ground_normal.Dot(velocity) / JPH::max(ground_normal.Dot(up), 0.05f));
    //END How fast it wants to go

    // Ground that moves away is still where it was, and would be in the way. So it is followed afterwards.
    JPH::Vec3 following = JPH::Vec3::sZero();
    if (is_walking) following = JPH::min(base.Dot(ground_normal), 0.0f) * ground_normal;
    const YPHYS_BODY_HANDLE old_ground = state.ground;

    character.SetLinearVelocity(total - following);
    // What it touches from before is only used in the air, and depends on nothing but the place then.
    if (!was_on_ground) character.RefreshContacts(filters.broad_phase, filters.layer, filters.body, filters.shape, world->scratch);
    const JPH::Vec3 old_position = JPH::Vec3(character.GetPosition());
    if (move->is_floating) {
        character.Update(dt, JPH::Vec3::sZero(), filters.broad_phase, filters.layer, filters.body, filters.shape, world->scratch);
    } else {
        JPH::CharacterVirtual::ExtendedUpdateSettings settings;
        const JPH::Vec3 down = -up * JPH::max(slot->desc.step_height, MIN_STICK_DISTANCE);
        settings.mStickToFloorStepDown = is_walking ? down : JPH::Vec3::sZero();
        settings.mWalkStairsStepUp = is_walking ? up * slot->desc.step_height : JPH::Vec3::sZero();
        character.ExtendedUpdate(dt, gravity, settings, filters.broad_phase, filters.layer, filters.body, filters.shape, world->scratch);
        // Jolt leaves it in the air where a slope going up ends.
        if (is_walking && !character.IsSupported()) character.StickToFloor(down, filters.broad_phase, filters.layer, filters.body, filters.shape, world->scratch);
        if (!following.IsNearZero()) {
            const Filters without_ground(world, *slot, move->ignored, move->ignored_count, &old_ground);
            if (!character.StickToFloor(following * dt, without_ground.broad_phase, without_ground.layer, without_ground.body, without_ground.shape, world->scratch)) {
                character.SetPosition(character.GetPosition() + following * dt);
            }
        }
    }

    //START What is left of it
    using State = JPH::CharacterVirtual::EGroundState;
    const State ground = character.GetGroundState();
    state.is_floating = move->is_floating;
    state.is_on_ground = !move->is_floating && !is_rising && (ground == State::OnGround || (ground == State::OnSteepGround && stands_on_edge(world, character, filters)));
    state.is_sliding = !move->is_floating && !state.is_on_ground && ground == State::OnSteepGround;
    ground_store(world, *slot);
    velocity = velocity_clip(world, character, filters, velocity, base, move->is_floating, state.is_on_ground);
    if (state.is_on_ground) {
        JPH::Vec3 ground_velocity;
        f32 ground_turn;
        ground_velocity_get(world, *slot, dt, ground_velocity, ground_turn);
        // It lands as fast as it was, also on something that moves.
        if (!was_on_ground) velocity += base - ground_velocity;
        velocity -= velocity.Dot(up) * up;
        base = ground_velocity;
        state.ground_velocity = from_jolt(ground_velocity);
    } else if (!move->is_floating) {
        base = velocity_clip(world, character, filters, base, JPH::Vec3::sZero(), false, false);
        // Held by something, it isn't falling faster and faster.
        const f32 wanted = velocity.Dot(up);
        const f32 achieved = (JPH::Vec3(character.GetPosition()) - old_position).Dot(up) / dt - base.Dot(up);
        if (wanted < 0.0f && achieved > wanted * 0.1f) velocity += (JPH::min(achieved, 0.0f) - wanted) * up;
    }
    state.position = from_jolt(JPH::Vec3(character.GetPosition()));
    state.velocity = from_jolt(velocity);
    state.carried_velocity = from_jolt(base);
    state.turn = turn;
    //END What is left of it
    return true;
}

static b8 character_state_get(void* memory, YPHYS_CHARACTER_HANDLE character, YPHYS_CHARACTER_STATE* out_state) {
    const CharacterSlot* slot = character_find(static_cast<World*>(memory), character);
    if (!slot) return false;
    *out_state = slot->state;
    out_state->height = slot->shape_height;
    return true;
}

static b8 character_state_set(void* memory, YPHYS_CHARACTER_HANDLE character, const YPHYS_CHARACTER_STATE* state) {
    World* world = static_cast<World*>(memory);
    CharacterSlot* slot = character_find(world, character);
    if (!slot) return false;
    const f32 height = JPH::max(state->height, slot->shape_radius * 2.0f);
    if (height != slot->shape_height) {
        const JPH::RefConst<JPH::Shape> shape = shape_make(height, slot->shape_radius);
        const Filters filters(world, *slot);
        slot->jolt->SetShape(shape, FLT_MAX, filters.broad_phase, filters.layer, filters.body, filters.shape, world->scratch);
        slot->jolt->SetInnerBodyShape(shape);
        slot->shape_height = height;
    }
    slot->state = *state;
    slot->jolt->SetPosition(JPH::RVec3(to_jolt(state->position)));
    slot->jolt->SetLinearVelocity(to_jolt(state->carried_velocity) + to_jolt(state->velocity));
    slot->jolt->SetMaxSlopeAngle(state->is_floating ? 0.0f : JPH::max(slot->desc.slope_limit, MIN_SLOPE_LIMIT));
    const Filters filters(world, *slot);
    slot->jolt->RefreshContacts(filters.broad_phase, filters.layer, filters.body, filters.shape, world->scratch);
    return true;
}

static b8 character_body_get(void* memory, YPHYS_CHARACTER_HANDLE character, YPHYS_BODY_HANDLE* out_body) {
    World* world = static_cast<World*>(memory);
    const CharacterSlot* slot = character_find(world, character);
    if (!slot) return false;
    out_body->index = slot->jolt->GetInnerBodyID().GetIndex();
    out_body->generation = world->bodies[out_body->index].generation;
    return true;
}

void character_shape_restore(World* world, CharacterSlot& slot, f32 height, f32 radius) {
    if (height == slot.shape_height && radius == slot.shape_radius) return;
    const JPH::RefConst<JPH::Shape> shape = shape_make(height, radius);
    const Filters filters(world, slot);
    slot.jolt->SetShape(shape, FLT_MAX, filters.broad_phase, filters.layer, filters.body, filters.shape, world->scratch);
    slot.jolt->SetInnerBodyShape(shape);
    slot.shape_height = height;
    slot.shape_radius = radius;
}

void characters_register(YPHYSICS_PLUGIN* plugin) {
    plugin->character_create = character_create;
    plugin->character_destroy = character_destroy;
    plugin->character_is_valid = character_is_valid;
    plugin->character_settings_set = character_settings_set;
    plugin->character_position_set = character_position_set;
    plugin->character_move = character_move;
    plugin->character_state_get = character_state_get;
    plugin->character_state_set = character_state_set;
    plugin->character_body_get = character_body_get;
}
