#include "jolt_world.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/PhysicsSettings.h>

#include <new>

#include "physics_jolt_plugin_main.h"

bool LayerTable::Acquire(u32 inLayer, u32 inMask, bool inIsMoving, Kind inKind, JPH::ObjectLayer& outLayer) {
    u32 place = (u32)mPairs.size();
    for (u32 i = 0; i < (u32)mPairs.size(); ++i) {
        if (mPairs[i].body_count && mPairs[i].layer == inLayer && mPairs[i].mask == inMask && mPairs[i].kind == inKind) {
            place = i;
            break;
        }
        if (!mPairs[i].body_count && place == mPairs.size()) place = i;
    }
    if (place == mPairs.size()) {
        if (place >= cMaxPairs) return false;
        mPairs.push_back({ 0, 0, cBody, 0 });
    }
    Pair& pair = mPairs[place];
    pair.layer = inLayer;
    pair.mask = inMask;
    pair.kind = inKind;
    ++pair.body_count;
    outLayer = (JPH::ObjectLayer)(place << 1 | (inIsMoving ? 1U : 0U));
    return true;
}

void LayerTable::Release(JPH::ObjectLayer inLayer) {
    JPH_ASSERT(mPairs[inLayer >> 1].body_count > 0);
    --mPairs[inLayer >> 1].body_count;
}

BodySlot* body_find(World* world, YPHYS_BODY_HANDLE body) {
    if (body.index >= world->bodies.size() || !(body.generation & 1U)) return nullptr;
    BodySlot& slot = world->bodies[body.index];
    return slot.generation == body.generation ? &slot : nullptr;
}

// A character's body is moved by the character alone.
static BodySlot* free_body_find(World* world, YPHYS_BODY_HANDLE body) {
    BodySlot* slot = body_find(world, body);
    return slot && !slot->is_character ? slot : nullptr;
}

// Contacts take by far the most. About twice what 512 boxes in a pile used.
static u64 scratch_size_get(const YPHYSICS_WORLD_CONFIG* config) {
    if (config->scratch_size) return config->scratch_size;
    return KIBIBYTES(256) + (u64)config->max_contact_constraints * 1024U + (u64)config->max_body_pairs * 16U + (u64)config->max_bodies * 64U;
}

static void* world_create(const YPHYSICS_WORLD_CONFIG* config) {
    if (config->max_bodies > JPH::PhysicsSystem::cMaxBodiesLimit || config->max_body_pairs > JPH::PhysicsSystem::cMaxBodyPairsLimit ||
        config->max_contact_constraints > JPH::PhysicsSystem::cMaxContactConstraintsLimit) {
        PRINT_ERROR("Can't create a physics world with %u bodies, %u pairs and %u contacts: too many.", config->max_bodies, config->max_body_pairs, config->max_contact_constraints);
        return nullptr;
    }
    void* memory = yallocate_aligned(sizeof(World), (u16)alignof(World), MEMORY_TAG_PHYSICS);
    if (!memory) return nullptr;
    if (!jolt_runtime_acquire()) {
        yfree(memory);
        return nullptr;
    }
    World* world = new (memory) World(scratch_size_get(config));
    if (!world->scratch.IsValid()) {
        PRINT_ERROR("Can't create a physics world: no memory for its scratch space.");
        world->~World();
        yfree(memory);
        jolt_runtime_release();
        return nullptr;
    }

    if (config->single_threaded || job_system_is_single_threaded()) {
        world->single_threaded_jobs.Init(JPH::cMaxPhysicsJobs);
    } else {
        world->jobs = new YJobSystem();
    }
    world->bodies.resize(config->max_bodies);
    world->shapes.resize(config->max_shapes);
    for (u32 i = config->max_shapes; i-- > 0;) {
        world->shapes[i].next_free = world->first_free_shape;
        world->first_free_shape = i;
    }
    world->system.Init(config->max_bodies, 0, config->max_body_pairs, config->max_contact_constraints, world->layers, world->broad_phase_filter, world->layer_filter);
    world->system.SetGravity(to_jolt(config->gravity));
    world->system.SetContactListener(&world->contacts);
    return world;
}

static void world_destroy(void* memory) {
    static_cast<World*>(memory)->~World();
    yfree(memory);
    jolt_runtime_release();
}

static u32 world_step(void* memory, f32 dt, u32 collision_steps) {
    World* world = static_cast<World*>(memory);
    JPH::JobSystem* jobs = &world->single_threaded_jobs;
    if (world->jobs) jobs = world->jobs;
    world->contacts.Begin();
    const JPH::EPhysicsUpdateError error = world->system.Update(dt, (int)collision_steps, &world->scratch, jobs);
    world->contacts.Finish();
    if (world->jobs) world->jobs->Clear();
    u32 flags = YPHYSICS_STEP_OK;
    if ((error & JPH::EPhysicsUpdateError::BodyPairCacheFull) != JPH::EPhysicsUpdateError::None) flags |= YPHYSICS_STEP_PAIRS_FULL;
    if ((error & (JPH::EPhysicsUpdateError::ManifoldCacheFull | JPH::EPhysicsUpdateError::ContactConstraintsFull)) != JPH::EPhysicsUpdateError::None) {
        flags |= YPHYSICS_STEP_CONTACTS_FULL;
    }
    return flags;
}

static void world_gravity_set(void* memory, Vector3 gravity) {
    static_cast<World*>(memory)->system.SetGravity(to_jolt(gravity));
}

static void world_stats(void* memory, YPHYSICS_WORLD_STATS* out_stats) {
    World* world = static_cast<World*>(memory);
    out_stats->body_count = world->system.GetNumBodies();
    out_stats->awake_body_count = world->system.GetNumActiveBodies(JPH::EBodyType::RigidBody);
    out_stats->shape_count = world->shape_count;
    out_stats->scratch_size = world->scratch.GetSize();
    out_stats->scratch_peak = world->scratch.GetPeak();
    out_stats->scratch_overflow_count = world->scratch.GetOverflowCount();
}

static b8 body_create(void* memory, const YPHYS_BODY_DESC* desc, YPHYS_BODY_HANDLE* out_body) {
    World* world = static_cast<World*>(memory);
    const ShapeSlot* shape = shape_find(world, desc->shape);
    if (!shape) {
        PRINT_ERROR("Can't create a body: its shape doesn't exist.");
        return false;
    }
    JPH::EMotionType motion = JPH::EMotionType::Static;
    switch (desc->type) {
        case YPHYS_BODY_TYPE_STATIC: break;
        case YPHYS_BODY_TYPE_KINEMATIC: motion = JPH::EMotionType::Kinematic; break;
        case YPHYS_BODY_TYPE_DYNAMIC: motion = JPH::EMotionType::Dynamic; break;
        default: PRINT_ERROR("Unknown body type %u.", (u32)desc->type); return false;
    }
    const bool is_static = motion == JPH::EMotionType::Static;
    const bool has_mesh = shape->shape->MustBeStatic();
    if (has_mesh && motion == JPH::EMotionType::Dynamic) {
        PRINT_ERROR("Can't create a dynamic body from a mesh. Use a hull, or several in a compound.");
        return false;
    }
    LayerTable::Kind kind = LayerTable::cBody;
    if (desc->is_sensor) kind = desc->detects_static ? LayerTable::cSensorWithStatic : LayerTable::cSensor;
    JPH::ObjectLayer layer;
    if (!world->layer_table.Acquire(desc->has_layers ? desc->layer : 1U, desc->has_layers ? desc->mask : ~0U, !is_static, kind, layer)) {
        PRINT_ERROR("Can't create a body: the world has %u different pairs of layer and mask already.", LayerTable::cMaxPairs);
        return false;
    }
    JPH::BodyCreationSettings settings(shape->shape, JPH::RVec3(to_jolt(desc->position)), to_jolt(desc->rotation), motion, layer);
    settings.mFriction = desc->friction;
    settings.mRestitution = desc->restitution;
    settings.mUserData = desc->user_data;
    settings.mIsSensor = desc->is_sensor;
    settings.mCollideKinematicVsNonDynamic = desc->is_sensor && desc->detects_static;
    if (!is_static) {
        settings.mLinearVelocity = to_jolt(desc->linear_velocity);
        settings.mAngularVelocity = to_jolt(desc->angular_velocity);
        settings.mLinearDamping = JPH::max(desc->linear_damping, 0.0f);
        settings.mAngularDamping = JPH::max(desc->angular_damping, 0.0f);
        settings.mGravityFactor = desc->has_gravity_factor ? desc->gravity_factor : 1.0f;
        settings.mAllowSleeping = !desc->never_sleeps && !desc->is_sensor;
        if (desc->is_continuous) settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
        if (has_mesh) {
            // A mesh has no volume to get a mass from. Kinematic bodies don't use it, but Jolt wants one.
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
            settings.mMassPropertiesOverride.SetMassAndInertiaOfSolidBox(JPH::Vec3::sOne(), 1000.0f);
        } else if (desc->mass > 0.0f) {
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass = desc->mass;
        }
    }
    const JPH::BodyID id = world->system.GetBodyInterface().CreateAndAddBody(settings, is_static || desc->starts_asleep ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
    if (id.IsInvalid()) {
        world->layer_table.Release(layer);
        PRINT_ERROR("Can't create a body: the world has %u already.", world->system.GetNumBodies());
        return false;
    }
    BodySlot& slot = world->bodies[id.GetIndex()];
    slot.id = id;
    slot.layer = layer;
    slot.reports_contacts = desc->reports_contacts || desc->is_sensor;
    ++slot.generation;
    out_body->index = id.GetIndex();
    out_body->generation = slot.generation;
    return true;
}

// What sleeps on a body has to notice that it goes away or changes, or it would hang in the air.
static void neighbours_wake(JPH::BodyInterface& bodies, const JPH::BodyID& id) {
    JPH::AABox bounds = bodies.GetTransformedShape(id).GetWorldSpaceBounds();
    bounds.ExpandBy(JPH::Vec3::sReplicate(0.05f));
    bodies.ActivateBodiesInAABox(bounds, {}, {});
}

static b8 body_destroy(void* memory, YPHYS_BODY_HANDLE body) {
    World* world = static_cast<World*>(memory);
    BodySlot* slot = free_body_find(world, body);
    if (!slot) return false;
    JPH::BodyInterface& bodies = world->system.GetBodyInterface();
    if (world->layer_table.GetKind(slot->layer) == LayerTable::cBody) neighbours_wake(bodies, slot->id);
    bodies.RemoveBody(slot->id);
    bodies.DestroyBody(slot->id);
    world->layer_table.Release(slot->layer);
    slot->id = JPH::BodyID();
    ++slot->generation;
    return true;
}

static b8 body_is_valid(void* memory, YPHYS_BODY_HANDLE body) {
    return body_find(static_cast<World*>(memory), body) != nullptr;
}

static b8 body_state_get(void* memory, YPHYS_BODY_HANDLE body, YPHYS_BODY_STATE* out_state) {
    World* world = static_cast<World*>(memory);
    const BodySlot* slot = body_find(world, body);
    if (!slot) return false;
    JPH::BodyLockRead lock(world->system.GetBodyLockInterface(), slot->id);
    if (!lock.Succeeded()) return false;
    const JPH::Body& jolt_body = lock.GetBody();
    out_state->position = from_jolt(JPH::Vec3(jolt_body.GetPosition()));
    out_state->rotation = from_jolt(jolt_body.GetRotation());
    out_state->linear_velocity = from_jolt(jolt_body.GetLinearVelocity());
    out_state->angular_velocity = from_jolt(jolt_body.GetAngularVelocity());
    out_state->is_awake = jolt_body.IsActive();
    return true;
}

static b8 body_transform_set(void* memory, YPHYS_BODY_HANDLE body, Vector3 position, Quaternion rotation) {
    World* world = static_cast<World*>(memory);
    const BodySlot* slot = free_body_find(world, body);
    if (!slot) return false;
    const bool is_sensor = LayerTable::sIsSensor(world->layer_table.GetKind(slot->layer));
    if (!is_sensor) neighbours_wake(world->system.GetBodyInterface(), slot->id);
    // Jolt ignores the wish to wake up a static body.
    world->system.GetBodyInterface().SetPositionAndRotation(slot->id, JPH::RVec3(to_jolt(position)), to_jolt(rotation), JPH::EActivation::Activate);
    return true;
}

static b8 body_velocity_set(void* memory, YPHYS_BODY_HANDLE body, Vector3 linear, Vector3 angular) {
    World* world = static_cast<World*>(memory);
    const BodySlot* slot = free_body_find(world, body);
    if (!slot) return false;
    JPH::BodyInterface& bodies = world->system.GetBodyInterface();
    if (bodies.GetMotionType(slot->id) == JPH::EMotionType::Static) return false;
    bodies.SetLinearAndAngularVelocity(slot->id, to_jolt(linear), to_jolt(angular));
    return true;
}

static b8 body_user_data_get(void* memory, YPHYS_BODY_HANDLE body, u64* out_user_data) {
    World* world = static_cast<World*>(memory);
    const BodySlot* slot = body_find(world, body);
    if (!slot) return false;
    *out_user_data = world->system.GetBodyInterface().GetUserData(slot->id);
    return true;
}

// Null if there is none, or it is of another type.
static const BodySlot* body_find_of_type(World* world, YPHYS_BODY_HANDLE body, JPH::EMotionType type) {
    const BodySlot* slot = free_body_find(world, body);
    return slot && world->system.GetBodyInterface().GetMotionType(slot->id) == type ? slot : nullptr;
}

static b8 body_move_to(void* memory, YPHYS_BODY_HANDLE body, Vector3 position, Quaternion rotation, f32 dt) {
    World* world = static_cast<World*>(memory);
    const BodySlot* slot = body_find_of_type(world, body, JPH::EMotionType::Kinematic);
    if (!slot) return false;
    world->system.GetBodyInterface().MoveKinematic(slot->id, JPH::RVec3(to_jolt(position)), to_jolt(rotation), dt);
    return true;
}

static b8 body_force_add(void* memory, YPHYS_BODY_HANDLE body, Vector3 force, Vector3 torque) {
    World* world = static_cast<World*>(memory);
    const BodySlot* slot = body_find_of_type(world, body, JPH::EMotionType::Dynamic);
    if (!slot) return false;
    world->system.GetBodyInterface().AddForceAndTorque(slot->id, to_jolt(force), to_jolt(torque));
    return true;
}

static b8 body_impulse_add(void* memory, YPHYS_BODY_HANDLE body, Vector3 impulse, Vector3 angular_impulse) {
    World* world = static_cast<World*>(memory);
    const BodySlot* slot = body_find_of_type(world, body, JPH::EMotionType::Dynamic);
    if (!slot) return false;
    JPH::BodyInterface& bodies = world->system.GetBodyInterface();
    bodies.AddImpulse(slot->id, to_jolt(impulse));
    bodies.AddAngularImpulse(slot->id, to_jolt(angular_impulse));
    return true;
}

static b8 body_impulse_add_at(void* memory, YPHYS_BODY_HANDLE body, Vector3 impulse, Vector3 point) {
    World* world = static_cast<World*>(memory);
    const BodySlot* slot = body_find_of_type(world, body, JPH::EMotionType::Dynamic);
    if (!slot) return false;
    world->system.GetBodyInterface().AddImpulse(slot->id, to_jolt(impulse), JPH::RVec3(to_jolt(point)));
    return true;
}

static b8 body_awake_set(void* memory, YPHYS_BODY_HANDLE body, b8 is_awake) {
    World* world = static_cast<World*>(memory);
    const BodySlot* slot = free_body_find(world, body);
    if (!slot || !LayerTable::sIsMoving(slot->layer)) return false;
    JPH::BodyInterface& bodies = world->system.GetBodyInterface();
    if (is_awake) {
        bodies.ActivateBody(slot->id);
    } else {
        bodies.DeactivateBody(slot->id);
    }
    return true;
}

static b8 body_layers_set(void* memory, YPHYS_BODY_HANDLE body, u32 layer, u32 mask) {
    World* world = static_cast<World*>(memory);
    BodySlot* slot = free_body_find(world, body);
    if (!slot) return false;
    const bool is_moving = LayerTable::sIsMoving(slot->layer);
    JPH::ObjectLayer jolt_layer;
    if (!world->layer_table.Acquire(layer, mask, is_moving, world->layer_table.GetKind(slot->layer), jolt_layer)) return false;
    JPH::BodyInterface& bodies = world->system.GetBodyInterface();
    neighbours_wake(bodies, slot->id);
    bodies.SetObjectLayer(slot->id, jolt_layer);
    world->layer_table.Release(slot->layer);
    slot->layer = jolt_layer;
    if (is_moving) bodies.ActivateBody(slot->id);
    return true;
}

static b8 body_material_set(void* memory, YPHYS_BODY_HANDLE body, f32 friction, f32 restitution) {
    World* world = static_cast<World*>(memory);
    const BodySlot* slot = body_find(world, body);
    if (!slot) return false;
    JPH::BodyInterface& bodies = world->system.GetBodyInterface();
    bodies.SetFriction(slot->id, JPH::max(friction, 0.0f));
    bodies.SetRestitution(slot->id, JPH::max(restitution, 0.0f));
    neighbours_wake(bodies, slot->id);  // it may slide now
    return true;
}

// Calls change(body) with a body that isn't static, and wakes it up. False for others.
template <class Change>
static bool moving_body_change(World* world, YPHYS_BODY_HANDLE body, const Change& change) {
    const BodySlot* slot = free_body_find(world, body);
    if (!slot || !LayerTable::sIsMoving(slot->layer)) return false;
    {
        JPH::BodyLockWrite lock(world->system.GetBodyLockInterface(), slot->id);
        if (!lock.Succeeded() || !change(lock.GetBody())) return false;
    }
    world->system.GetBodyInterface().ActivateBody(slot->id);
    return true;
}

static b8 body_damping_set(void* memory, YPHYS_BODY_HANDLE body, f32 linear, f32 angular) {
    return moving_body_change(static_cast<World*>(memory), body, [&](JPH::Body& jolt_body) {
        jolt_body.GetMotionProperties()->SetLinearDamping(JPH::max(linear, 0.0f));
        jolt_body.GetMotionProperties()->SetAngularDamping(JPH::max(angular, 0.0f));
        return true;
    });
}

static b8 body_gravity_factor_set(void* memory, YPHYS_BODY_HANDLE body, f32 factor) {
    return moving_body_change(static_cast<World*>(memory), body, [&](JPH::Body& jolt_body) {
        jolt_body.GetMotionProperties()->SetGravityFactor(factor);
        return true;
    });
}

static b8 body_mass_set(void* memory, YPHYS_BODY_HANDLE body, f32 mass) {
    return moving_body_change(static_cast<World*>(memory), body, [&](JPH::Body& jolt_body) {
        if (!jolt_body.IsDynamic()) return false;
        JPH::MassProperties properties = jolt_body.GetShape()->GetMassProperties();
        if (mass > 0.0f) properties.ScaleToMass(mass);
        jolt_body.GetMotionProperties()->SetMassProperties(JPH::EAllowedDOFs::All, properties);
        return true;
    });
}

static b8 body_continuous_set(void* memory, YPHYS_BODY_HANDLE body, b8 is_continuous) {
    World* world = static_cast<World*>(memory);
    const BodySlot* slot = free_body_find(world, body);
    if (!slot || !LayerTable::sIsMoving(slot->layer)) return false;
    world->system.GetBodyInterface().SetMotionQuality(slot->id, is_continuous ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete);
    return true;
}

static b8 body_never_sleeps_set(void* memory, YPHYS_BODY_HANDLE body, b8 never_sleeps) {
    return moving_body_change(static_cast<World*>(memory), body, [&](JPH::Body& jolt_body) {
        jolt_body.SetAllowSleeping(!never_sleeps && !jolt_body.IsSensor());
        return true;
    });
}

b8 physics_jolt_create(void* out_interface) {
    YPHYSICS_PLUGIN* plugin = static_cast<YPHYSICS_PLUGIN*>(out_interface);
    if (!plugin) return false;
    plugin->version = YPHYSICS_PLUGIN_VERSION;
    plugin->name = "physics_jolt";
    plugin->world_create = world_create;
    plugin->world_destroy = world_destroy;
    plugin->world_step = world_step;
    plugin->world_gravity_set = world_gravity_set;
    plugin->world_stats = world_stats;
    plugin->body_create = body_create;
    plugin->body_destroy = body_destroy;
    plugin->body_is_valid = body_is_valid;
    plugin->body_state_get = body_state_get;
    plugin->body_transform_set = body_transform_set;
    plugin->body_velocity_set = body_velocity_set;
    plugin->body_user_data_get = body_user_data_get;
    plugin->body_move_to = body_move_to;
    plugin->body_force_add = body_force_add;
    plugin->body_impulse_add = body_impulse_add;
    plugin->body_impulse_add_at = body_impulse_add_at;
    plugin->body_awake_set = body_awake_set;
    plugin->body_layers_set = body_layers_set;
    plugin->body_material_set = body_material_set;
    plugin->body_damping_set = body_damping_set;
    plugin->body_gravity_factor_set = body_gravity_factor_set;
    plugin->body_mass_set = body_mass_set;
    plugin->body_continuous_set = body_continuous_set;
    plugin->body_never_sleeps_set = body_never_sleeps_set;
    shapes_register(plugin);
    queries_register(plugin);
    contacts_register(plugin);
    lines_register(plugin);
    characters_register(plugin);
    snapshot_register(plugin);
    return true;
}
