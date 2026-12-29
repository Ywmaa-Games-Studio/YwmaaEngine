#include "jolt_world.h"

#include <Jolt/Physics/Body/BodyLock.h>

#include <algorithm>

namespace {

constexpr u32 FIRST_CAPACITY = 256;

bool is_before(const YPHYS_CONTACT& a, const YPHYS_CONTACT& b) {
    if (a.a.index != b.a.index) return a.a.index < b.a.index;
    if (a.b.index != b.b.index) return a.b.index < b.b.index;
    // The deepest first, which is the one that stays. The rest only makes the order the same with any number of threads.
    if (a.depth != b.depth) return a.depth > b.depth;
    if (a.position.x != b.position.x) return a.position.x < b.position.x;
    if (a.position.y != b.position.y) return a.position.y < b.position.y;
    return a.position.z < b.position.z;
}

bool is_same_pair(const YPHYS_CONTACT& a, const YPHYS_CONTACT& b) { return a.a.index == b.a.index && a.b.index == b.b.index; }

YPHYS_CONTACT contact_make(const JPH::Array<BodySlot>& bodies, const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold) {
    const bool is_swapped = body1.GetID().GetIndex() > body2.GetID().GetIndex();
    const JPH::Body& a = is_swapped ? body2 : body1;
    const JPH::Body& b = is_swapped ? body1 : body2;
    // The middle of where they touch.
    JPH::Vec3 middle = JPH::Vec3::sZero();
    for (const JPH::Vec3& point : manifold.mRelativeContactPointsOn1) middle += point;
    if (!manifold.mRelativeContactPointsOn1.empty()) middle /= (f32)manifold.mRelativeContactPointsOn1.size();
    YPHYS_CONTACT contact = {};
    contact.a.index = a.GetID().GetIndex();
    contact.a.generation = bodies[contact.a.index].generation;
    contact.b.index = b.GetID().GetIndex();
    contact.b.generation = bodies[contact.b.index].generation;
    contact.user_data_a = a.GetUserData();
    contact.user_data_b = b.GetUserData();
    contact.position = from_jolt(JPH::Vec3(manifold.mBaseOffset) + middle);
    contact.normal = from_jolt(is_swapped ? -manifold.mWorldSpaceNormal : manifold.mWorldSpaceNormal);
    contact.depth = manifold.mPenetrationDepth;
    return contact;
}

}  // namespace

void ContactList::OnContactAdded(const JPH::Body& inBody1, const JPH::Body& inBody2, const JPH::ContactManifold& inManifold, JPH::ContactSettings&) {
    if (!mBodies[inBody1.GetID().GetIndex()].reports_contacts && !mBodies[inBody2.GetID().GetIndex()].reports_contacts) return;
    const YPHYS_CONTACT contact = contact_make(mBodies, inBody1, inBody2, inManifold);
    const u32 place = mCount.fetch_add(1, std::memory_order_relaxed);
    if (place < mContacts.size()) {
        mContacts[place] = contact;
        return;
    }
    std::lock_guard lock(mMutex);
    mMore.push_back(contact);
}

void ContactList::OnContactPersisted(const JPH::Body& inBody1, const JPH::Body& inBody2, const JPH::ContactManifold& inManifold, JPH::ContactSettings& ioSettings) {
    OnContactAdded(inBody1, inBody2, inManifold, ioSettings);
}

void ContactList::Begin() {
    // resize never gives memory back, so this only allocates when there were more than ever before.
    mContacts.resize(JPH::max((u32)mContacts.capacity(), FIRST_CAPACITY));
    mCount.store(0, std::memory_order_relaxed);
}

void ContactList::Finish() {
    mContacts.resize(JPH::min(mCount.load(std::memory_order_relaxed), (u32)mContacts.size()));
    for (const YPHYS_CONTACT& contact : mMore) mContacts.push_back(contact);
    mMore.clear();
    std::sort(mContacts.begin(), mContacts.end(), is_before);
    mContacts.erase(std::unique(mContacts.begin(), mContacts.end(), is_same_pair), mContacts.end());
}

void ContactList::Restore(const YPHYS_CONTACT* contacts, u32 count) {
    mContacts.resize(count);
    for (u32 i = 0; i < count; ++i) mContacts[i] = contacts[i];
    mMore.clear();
    mCount.store(0, std::memory_order_relaxed);
}

static u32 contacts_get(void* memory, const YPHYS_CONTACT** out_contacts) {
    const World* world = static_cast<World*>(memory);
    const JPH::Array<YPHYS_CONTACT>& contacts = world->contacts.GetContacts();
    *out_contacts = contacts.data();
    return (u32)contacts.size();
}

static u32 awake_bodies_get(void* memory, u32 first, YPHYS_AWAKE_BODY* out_bodies, u32 max_bodies) {
    World* world = static_cast<World*>(memory);
    // Nobody steps now, so nothing has to be locked.
    const JPH::BodyID* ids = world->system.GetActiveBodiesUnsafe(JPH::EBodyType::RigidBody);
    const u32 awake_count = world->system.GetNumActiveBodies(JPH::EBodyType::RigidBody);
    const JPH::BodyLockInterfaceNoLock& bodies = world->system.GetBodyLockInterfaceNoLock();
    u32 count = 0;
    for (u32 i = 0; i < awake_count && count < max_bodies; ++i) {
        const JPH::Body* body = bodies.TryGetBody(ids[i]);
        if (!body || body->IsSensor()) continue;
        if (first > 0) {
            --first;
            continue;
        }
        YPHYS_AWAKE_BODY& out = out_bodies[count++];
        out.body.index = ids[i].GetIndex();
        out.body.generation = world->bodies[out.body.index].generation;
        out.user_data = body->GetUserData();
        out.state.position = from_jolt(JPH::Vec3(body->GetPosition()));
        out.state.rotation = from_jolt(body->GetRotation());
        out.state.linear_velocity = from_jolt(body->GetLinearVelocity());
        out.state.angular_velocity = from_jolt(body->GetAngularVelocity());
        out.state.is_awake = true;
    }
    return count;
}

static b8 body_reports_contacts_set(void* memory, YPHYS_BODY_HANDLE body, b8 reports_contacts) {
    World* world = static_cast<World*>(memory);
    BodySlot* slot = body_find(world, body);
    if (!slot) return false;
    slot->reports_contacts = reports_contacts || LayerTable::sIsSensor(world->layer_table.GetKind(slot->layer));
    return true;
}

void contacts_register(YPHYSICS_PLUGIN* plugin) {
    plugin->contacts_get = contacts_get;
    plugin->awake_bodies_get = awake_bodies_get;
    plugin->body_reports_contacts_set = body_reports_contacts_set;
}
