#include "jolt_world.h"

#include <Jolt/Physics/StateRecorder.h>

#include <cstring>
#include <limits>

using JPH::uint64;

namespace {

constexpr u32 SNAPSHOT_MAGIC = 0x53485059U;  // "YPHS"
constexpr u32 SNAPSHOT_FORMAT_VERSION = 1U;
[[maybe_unused]] constexpr u32 SNAPSHOT_FLAG_DETERMINISTIC = 1U << 0;
constexpr u64 SNAPSHOT_HEADER_SIZE = 56U;
constexpr u64 BODY_TOPO_RECORD_SIZE = 12U;
constexpr u64 CHAR_TOPO_RECORD_SIZE = 8U;
constexpr u64 CHAR_STATE_RECORD_SIZE = 97U;
constexpr u64 CONTACT_RECORD_SIZE = 60U;
constexpr f32 MIN_CHAR_RADIUS = 0.05f;
constexpr u32 STACK_CONTACT_CAP = 256U;

constexpr u64 FNV1A_OFFSET = 14695981039346656037ULL;
constexpr u64 FNV1A_PRIME = 1099511628211ULL;

static_assert(sizeof(u32) == 4 && sizeof(u64) == 8 && sizeof(f32) == 4);

u32 snapshot_flags_get() {
#ifdef JPH_CROSS_PLATFORM_DETERMINISTIC
    return SNAPSHOT_FLAG_DETERMINISTIC;
#else
    return 0U;
#endif
}

bool add_u64_checked(u64 a, u64 b, u64* out) {
    if (b > std::numeric_limits<u64>::max() - a) return false;
    *out = a + b;
    return true;
}

bool mul_u64_checked(u64 a, u64 b, u64* out) {
    if (a != 0 && b > std::numeric_limits<u64>::max() / a) return false;
    *out = a * b;
    return true;
}

// Little-endian raw readers/writers for pre-validation and header patching.
u32 le_read_u32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

u64 le_read_u64(const u8* p) {
    return (u64)le_read_u32(p) | ((u64)le_read_u32(p + 4) << 32);
}

f32 le_read_f32(const u8* p) {
    const u32 bits = le_read_u32(p);
    f32 v = 0.0f;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}

void le_write_u32(u8* p, u32 v) {
    p[0] = (u8)(v & 0xFFU);
    p[1] = (u8)((v >> 8) & 0xFFU);
    p[2] = (u8)((v >> 16) & 0xFFU);
    p[3] = (u8)((v >> 24) & 0xFFU);
}

void le_write_u64(u8* p, u64 v) {
    le_write_u32(p, (u32)(v & 0xFFFFFFFFULL));
    le_write_u32(p + 4, (u32)(v >> 32));
}

// Zero-allocation StateRecorder backed by caller memory (or measure-only cursor).
class BufferStateRecorder final : public JPH::StateRecorder {
public:
    BufferStateRecorder(u8* write_buf, u64 capacity, bool measure_only)
        : mWrite(write_buf), mCapacity(capacity), mMeasureOnly(measure_only) {}

    BufferStateRecorder(const u8* read_buf, u64 size)
        : mRead(read_buf), mLimit(size), mReading(true) {}

    void WriteBytes(const void* inData, size_t inNumBytes) override {
        const u64 n = (u64)inNumBytes;
        if (!mMeasureOnly && !mOverflow) {
            if (n <= mCapacity - mCursor && mWrite) {
                std::memcpy(mWrite + mCursor, inData, inNumBytes);
            } else {
                mOverflow = true;
            }
        }
        if (n > std::numeric_limits<u64>::max() - mCursor) {
            mOverflow = true;
            mFailed = true;
            mCursor = std::numeric_limits<u64>::max();
            return;
        }
        mCursor += n;
    }

    void ReadBytes(void* outData, size_t inNumBytes) override {
        const u64 n = (u64)inNumBytes;
        if (!mReading || mFailed || !mRead || n > mLimit - mCursor) {
            mFailed = true;
            mEOF = true;
            if (outData && inNumBytes) std::memset(outData, 0, inNumBytes);
            return;
        }
        if (inNumBytes) std::memcpy(outData, mRead + mCursor, inNumBytes);
        mCursor += n;
    }

    bool IsEOF() const override { return mEOF; }
    bool IsFailed() const override { return mFailed || mOverflow; }

    u64 Cursor() const { return mCursor; }
    u64 Remaining() const { return mReading ? (mLimit - mCursor) : 0; }
    bool IsOverflow() const { return mOverflow; }
    bool IsMeasureOnly() const { return mMeasureOnly; }

    void PatchU32(u64 offset, u32 value) {
        if (!mMeasureOnly && !mOverflow && mWrite && offset <= mCapacity && (mCapacity - offset) >= 4U) {
            le_write_u32(mWrite + offset, value);
        }
    }

    void PatchU64(u64 offset, u64 value) {
        if (!mMeasureOnly && !mOverflow && mWrite && offset <= mCapacity && (mCapacity - offset) >= 8U) {
            le_write_u64(mWrite + offset, value);
        }
    }

private:
    u8* mWrite = nullptr;
    const u8* mRead = nullptr;
    u64 mCapacity = 0;
    u64 mLimit = 0;
    u64 mCursor = 0;
    bool mMeasureOnly = false;
    bool mReading = false;
    bool mOverflow = false;
    bool mFailed = false;
    bool mEOF = false;
};

// Zero-allocation streaming FNV-1a 64-bit StateRecorder.
class HashStateRecorder final : public JPH::StateRecorder {
public:
    void WriteBytes(const void* inData, size_t inNumBytes) override {
        const u8* bytes = static_cast<const u8*>(inData);
        u64 h = mHash;
        for (size_t i = 0; i < inNumBytes; ++i) {
            h ^= (u64)bytes[i];
            h *= FNV1A_PRIME;
        }
        mHash = h;
    }

    void ReadBytes(void* outData, size_t inNumBytes) override {
        mFailed = true;
        if (outData && inNumBytes) std::memset(outData, 0, inNumBytes);
    }

    bool IsEOF() const override { return false; }
    bool IsFailed() const override { return mFailed; }
    u64 Hash() const { return mHash; }

private:
    u64 mHash = FNV1A_OFFSET;
    bool mFailed = false;
};

void write_u8(JPH::StateRecorder& rec, u8 v) { rec.WriteBytes(&v, 1); }

void write_u32(JPH::StateRecorder& rec, u32 v) {
    u8 b[4];
    le_write_u32(b, v);
    rec.WriteBytes(b, 4);
}

void write_u64(JPH::StateRecorder& rec, u64 v) {
    u8 b[8];
    le_write_u64(b, v);
    rec.WriteBytes(b, 8);
}

void write_f32(JPH::StateRecorder& rec, f32 v) {
    u32 bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    write_u32(rec, bits);
}

void write_vec3(JPH::StateRecorder& rec, Vector3 v) {
    write_f32(rec, v.x);
    write_f32(rec, v.y);
    write_f32(rec, v.z);
}

void write_char_state(JPH::StateRecorder& rec, const YPHYS_CHARACTER_STATE& s, f32 shape_height) {
    write_vec3(rec, s.position);
    write_vec3(rec, s.velocity);
    write_vec3(rec, s.carried_velocity);
    write_f32(rec, shape_height);
    write_f32(rec, s.turn);
    const u8 flags = (u8)((s.is_floating ? 1U : 0U) | (s.is_on_ground ? 2U : 0U) | (s.is_sliding ? 4U : 0U));
    write_u8(rec, flags);
    write_u32(rec, s.ground.index);
    write_u32(rec, s.ground.generation);
    write_u64(rec, s.ground_user_data);
    write_vec3(rec, s.ground_position);
    write_vec3(rec, s.ground_normal);
    write_vec3(rec, s.ground_velocity);
}

void write_contact(JPH::StateRecorder& rec, const YPHYS_CONTACT& c) {
    write_u32(rec, c.a.index);
    write_u32(rec, c.a.generation);
    write_u32(rec, c.b.index);
    write_u32(rec, c.b.generation);
    write_u64(rec, c.user_data_a);
    write_u64(rec, c.user_data_b);
    write_vec3(rec, c.position);
    write_vec3(rec, c.normal);
    write_f32(rec, c.depth);
}

u8 read_u8(JPH::StateRecorder& rec) {
    u8 v = 0;
    rec.ReadBytes(&v, 1);
    return v;
}

u32 read_u32(JPH::StateRecorder& rec) {
    u8 b[4] = {};
    rec.ReadBytes(b, 4);
    return le_read_u32(b);
}

u64 read_u64(JPH::StateRecorder& rec) {
    u8 b[8] = {};
    rec.ReadBytes(b, 8);
    return le_read_u64(b);
}

f32 read_f32(JPH::StateRecorder& rec) {
    const u32 bits = read_u32(rec);
    f32 v = 0.0f;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}

Vector3 read_vec3(JPH::StateRecorder& rec) {
    Vector3 v = {};
    v.x = read_f32(rec);
    v.y = read_f32(rec);
    v.z = read_f32(rec);
    return v;
}

void read_char_state(JPH::StateRecorder& rec, YPHYS_CHARACTER_STATE& s) {
    s = {};
    s.position = read_vec3(rec);
    s.velocity = read_vec3(rec);
    s.carried_velocity = read_vec3(rec);
    s.height = read_f32(rec);
    s.turn = read_f32(rec);
    const u8 flags = read_u8(rec);
    s.is_floating = (flags & 1U) != 0;
    s.is_on_ground = (flags & 2U) != 0;
    s.is_sliding = (flags & 4U) != 0;
    s.ground.index = read_u32(rec);
    s.ground.generation = read_u32(rec);
    s.ground_user_data = read_u64(rec);
    s.ground_position = read_vec3(rec);
    s.ground_normal = read_vec3(rec);
    s.ground_velocity = read_vec3(rec);
}

void read_contact(const u8* p, YPHYS_CONTACT& c) {
    c = {};
    c.a.index = le_read_u32(p + 0);
    c.a.generation = le_read_u32(p + 4);
    c.b.index = le_read_u32(p + 8);
    c.b.generation = le_read_u32(p + 12);
    c.user_data_a = le_read_u64(p + 16);
    c.user_data_b = le_read_u64(p + 24);
    c.position.x = le_read_f32(p + 32);
    c.position.y = le_read_f32(p + 36);
    c.position.z = le_read_f32(p + 40);
    c.normal.x = le_read_f32(p + 44);
    c.normal.y = le_read_f32(p + 48);
    c.normal.z = le_read_f32(p + 52);
    c.depth = le_read_f32(p + 56);
}

u32 count_live_bodies(const World* world) {
    u32 count = 0;
    for (const BodySlot& slot : world->bodies) {
        if ((slot.generation & 1U) != 0) ++count;
    }
    return count;
}

u32 count_live_characters(const World* world) {
    u32 count = 0;
    for (const CharacterSlot& slot : world->characters) {
        if ((slot.generation & 1U) != 0 && slot.jolt != nullptr) ++count;
    }
    return count;
}

void write_topology(const World* world, JPH::StateRecorder& rec) {
    for (u32 i = 0; i < (u32)world->bodies.size(); ++i) {
        const BodySlot& slot = world->bodies[i];
        if ((slot.generation & 1U) == 0) continue;
        write_u32(rec, i);
        write_u32(rec, slot.generation);
        write_u32(rec, slot.id.GetIndexAndSequenceNumber());
    }
    for (u32 i = 0; i < (u32)world->characters.size(); ++i) {
        const CharacterSlot& slot = world->characters[i];
        if ((slot.generation & 1U) == 0 || slot.jolt == nullptr) continue;
        write_u32(rec, i);
        write_u32(rec, slot.generation);
    }
}

void write_contacts(const World* world, JPH::StateRecorder& rec) {
    const JPH::Array<YPHYS_CONTACT>& contacts = world->contacts.GetContacts();
    for (const YPHYS_CONTACT& c : contacts) {
        write_contact(rec, c);
    }
}

b8 world_snapshot_save(void* memory, void* out_buffer, u64 buffer_capacity, u64* out_size) {
    if (!out_size) return false;
    *out_size = 0;
    const World* world = static_cast<const World*>(memory);
    const u32 body_count = count_live_bodies(world);
    const u32 char_count = count_live_characters(world);
    const u32 contact_count = (u32)world->contacts.GetContacts().size();
    const u32 flags = snapshot_flags_get();

    const bool measure_only = (out_buffer == nullptr);
    BufferStateRecorder rec(static_cast<u8*>(out_buffer), measure_only ? 0 : buffer_capacity, measure_only);

    // Header (56 bytes); jolt_size, characters_size, total_size patched below.
    write_u32(rec, SNAPSHOT_MAGIC);
    write_u32(rec, SNAPSHOT_FORMAT_VERSION);
    write_u64(rec, (u64)JPH_VERSION_ID);
    write_u32(rec, body_count);
    write_u32(rec, char_count);
    write_u32(rec, contact_count);
    write_u32(rec, flags);
    write_u64(rec, 0);
    write_u64(rec, 0);
    write_u64(rec, 0);

    // Section 1: topology tables.
    write_topology(world, rec);

    // Section 2: Jolt PhysicsSystem state.
    const u64 jolt_start = rec.Cursor();
    world->system.SaveState(rec, JPH::EStateRecorderState::All);
    const u64 jolt_size = rec.Cursor() - jolt_start;

    // Section 3: characters state.
    const u64 chars_start = rec.Cursor();
    for (u32 i = 0; i < (u32)world->characters.size(); ++i) {
        const CharacterSlot& slot = world->characters[i];
        if ((slot.generation & 1U) == 0 || slot.jolt == nullptr) continue;
        write_u32(rec, i);
        write_u32(rec, slot.generation);
        write_f32(rec, slot.shape_height);
        write_f32(rec, slot.shape_radius);
        write_char_state(rec, slot.state, slot.shape_height);
        const u64 size_pos = rec.Cursor();
        write_u32(rec, 0);
        const u64 c_start = rec.Cursor();
        slot.jolt->SaveState(rec);
        const u64 c_size = rec.Cursor() - c_start;
        if (c_size > 0xFFFFFFFFULL) return false;
        rec.PatchU32(size_pos, (u32)c_size);
    }
    const u64 chars_size = rec.Cursor() - chars_start;

    // Section 4: last-step contacts.
    write_contacts(world, rec);

    const u64 total_size = rec.Cursor();
    *out_size = total_size;
    if (rec.IsFailed()) return false;

    rec.PatchU64(32, jolt_size);
    rec.PatchU64(40, chars_size);
    rec.PatchU64(48, total_size);
    return true;
}

b8 world_snapshot_restore(void* memory, const void* buffer, u64 size) {
    if (!buffer || size < SNAPSHOT_HEADER_SIZE) return false;
    World* world = static_cast<World*>(memory);
    const u8* bytes = static_cast<const u8*>(buffer);

    // 1. Parse and validate header.
    const u32 magic = le_read_u32(bytes + 0);
    const u32 format_version = le_read_u32(bytes + 4);
    const u64 jolt_version_id = le_read_u64(bytes + 8);
    const u32 body_count = le_read_u32(bytes + 16);
    const u32 char_count = le_read_u32(bytes + 20);
    const u32 contact_count = le_read_u32(bytes + 24);
    const u64 jolt_size = le_read_u64(bytes + 32);
    const u64 chars_size = le_read_u64(bytes + 40);
    const u64 total_size = le_read_u64(bytes + 48);

    if (magic != SNAPSHOT_MAGIC || format_version != SNAPSHOT_FORMAT_VERSION || jolt_version_id != (u64)JPH_VERSION_ID) {
        return false;
    }
    if (total_size != size) return false;

    // 2. Overflow-safe section layout check.
    u64 body_topo_bytes = 0, char_topo_bytes = 0, contact_bytes = 0;
    u64 cursor = SNAPSHOT_HEADER_SIZE;
    if (!mul_u64_checked((u64)body_count, BODY_TOPO_RECORD_SIZE, &body_topo_bytes)) return false;
    if (!mul_u64_checked((u64)char_count, CHAR_TOPO_RECORD_SIZE, &char_topo_bytes)) return false;
    if (!mul_u64_checked((u64)contact_count, CONTACT_RECORD_SIZE, &contact_bytes)) return false;
    const u64 body_topo_offset = cursor;
    if (!add_u64_checked(cursor, body_topo_bytes, &cursor)) return false;
    const u64 char_topo_offset = cursor;
    if (!add_u64_checked(cursor, char_topo_bytes, &cursor)) return false;
    const u64 jolt_offset = cursor;
    if (!add_u64_checked(cursor, jolt_size, &cursor)) return false;
    const u64 chars_offset = cursor;
    if (!add_u64_checked(cursor, chars_size, &cursor)) return false;
    const u64 contacts_offset = cursor;
    if (!add_u64_checked(cursor, contact_bytes, &cursor)) return false;
    if (cursor != total_size) return false;

    // 3. Validate live counts match the target world before touching any Jolt state.
    if (world->system.GetNumBodies() != body_count || count_live_bodies(world) != body_count) return false;
    if (count_live_characters(world) != char_count) return false;

    // 4. Pre-validate body topology (strictly ascending indices prevents duplicates).
    const JPH::BodyLockInterfaceNoLock& lock_iface = world->system.GetBodyLockInterfaceNoLock();
    for (u32 i = 0; i < body_count; ++i) {
        const u8* p = bytes + body_topo_offset + (u64)i * BODY_TOPO_RECORD_SIZE;
        const u32 index = le_read_u32(p + 0);
        const u32 generation = le_read_u32(p + 4);
        const u32 jolt_id_raw = le_read_u32(p + 8);
        if (i > 0) {
            const u32 prev_index = le_read_u32(bytes + body_topo_offset + (u64)(i - 1) * BODY_TOPO_RECORD_SIZE);
            if (index <= prev_index) return false;
        }
        if (index >= (u32)world->bodies.size() || (generation & 1U) == 0) return false;
        const BodySlot& slot = world->bodies[index];
        if (slot.generation != generation || slot.id.GetIndexAndSequenceNumber() != jolt_id_raw) return false;
        if (lock_iface.TryGetBody(slot.id) == nullptr) return false;
    }

    // 5. Pre-validate character topology (strictly ascending indices).
    for (u32 i = 0; i < char_count; ++i) {
        const u8* p = bytes + char_topo_offset + (u64)i * CHAR_TOPO_RECORD_SIZE;
        const u32 index = le_read_u32(p + 0);
        const u32 generation = le_read_u32(p + 4);
        if (i > 0) {
            const u32 prev_index = le_read_u32(bytes + char_topo_offset + (u64)(i - 1) * CHAR_TOPO_RECORD_SIZE);
            if (index <= prev_index) return false;
        }
        if (index >= (u32)world->characters.size() || (generation & 1U) == 0) return false;
        const CharacterSlot& slot = world->characters[index];
        if (slot.generation != generation || slot.jolt == nullptr) return false;
    }

    // 6. Pre-scan Section 3 character record framing.
    {
        u64 c_off = 0;
        const u64 fixed_prefix = 16U + CHAR_STATE_RECORD_SIZE + 4U;
        for (u32 i = 0; i < char_count; ++i) {
            if (chars_size - c_off < fixed_prefix) return false;
            const u8* topo_p = bytes + char_topo_offset + (u64)i * CHAR_TOPO_RECORD_SIZE;
            const u32 expected_index = le_read_u32(topo_p + 0);
            const u32 expected_gen = le_read_u32(topo_p + 4);
            const u8* cp = bytes + chars_offset + c_off;
            const u32 index = le_read_u32(cp + 0);
            const u32 generation = le_read_u32(cp + 4);
            const f32 shape_height = le_read_f32(cp + 8);
            const f32 shape_radius = le_read_f32(cp + 12);
            if (index != expected_index || generation != expected_gen) return false;
            if (!(shape_radius >= MIN_CHAR_RADIUS) || !(shape_height >= shape_radius * 2.0f)) return false;
            const u32 jolt_char_bytes = le_read_u32(cp + 16U + CHAR_STATE_RECORD_SIZE);
            c_off += fixed_prefix;
            if ((u64)jolt_char_bytes > chars_size - c_off) return false;
            c_off += (u64)jolt_char_bytes;
        }
        if (c_off != chars_size) return false;
    }

    // All pre-checks passed: now restore world state.
    // Restore character capsule shapes first so SetInnerBodyShape's COM update and
    // contact-cache invalidation do not clobber the restored PhysicsSystem state below.
    {
        u64 c_off = 0;
        const u64 fixed_prefix = 16U + CHAR_STATE_RECORD_SIZE + 4U;
        for (u32 i = 0; i < char_count; ++i) {
            const u8* cp = bytes + chars_offset + c_off;
            const u32 index = le_read_u32(cp + 0);
            const f32 shape_height = le_read_f32(cp + 8);
            const f32 shape_radius = le_read_f32(cp + 12);
            character_shape_restore(world, world->characters[index], shape_height, shape_radius);
            const u32 jolt_char_bytes = le_read_u32(cp + 16U + CHAR_STATE_RECORD_SIZE);
            c_off += fixed_prefix + (u64)jolt_char_bytes;
        }
    }

    // Section 2: Jolt PhysicsSystem state.
    BufferStateRecorder jolt_rec(bytes + jolt_offset, jolt_size);
    if (!world->system.RestoreState(jolt_rec) || jolt_rec.IsFailed() || jolt_rec.Remaining() != 0) {
        return false;
    }

    // Section 3: characters state.
    {
        u64 c_off = 0;
        const u64 fixed_prefix = 16U + CHAR_STATE_RECORD_SIZE + 4U;
        for (u32 i = 0; i < char_count; ++i) {
            const u8* cp = bytes + chars_offset + c_off;
            const u32 index = le_read_u32(cp + 0);
            CharacterSlot& slot = world->characters[index];

            BufferStateRecorder state_rec(cp + 16U, CHAR_STATE_RECORD_SIZE);
            read_char_state(state_rec, slot.state);
            if (state_rec.IsFailed() || state_rec.Remaining() != 0) return false;

            const u32 jolt_char_bytes = le_read_u32(cp + 16U + CHAR_STATE_RECORD_SIZE);
            BufferStateRecorder char_rec(cp + fixed_prefix, (u64)jolt_char_bytes);
            slot.jolt->RestoreState(char_rec);
            if (char_rec.IsFailed() || char_rec.Remaining() != 0) return false;
            c_off += fixed_prefix + (u64)jolt_char_bytes;
        }
    }

    // Section 4: last-step contacts.
    if (contact_count == 0) {
        world->contacts.Restore(nullptr, 0);
    } else if (contact_count <= STACK_CONTACT_CAP) {
        YPHYS_CONTACT stack_contacts[STACK_CONTACT_CAP];
        for (u32 i = 0; i < contact_count; ++i) {
            read_contact(bytes + contacts_offset + (u64)i * CONTACT_RECORD_SIZE, stack_contacts[i]);
        }
        world->contacts.Restore(stack_contacts, contact_count);
    } else {
        JPH::Array<YPHYS_CONTACT> temp_contacts;
        temp_contacts.resize(contact_count);
        for (u32 i = 0; i < contact_count; ++i) {
            read_contact(bytes + contacts_offset + (u64)i * CONTACT_RECORD_SIZE, temp_contacts[i]);
        }
        world->contacts.Restore(temp_contacts.data(), contact_count);
    }

    JPH_ASSERT(world->scratch.GetAllocated() == 0);
    return true;
}

b8 world_snapshot_hash(void* memory, u64* out_hash) {
    if (!out_hash) return false;
    *out_hash = 0;
    const World* world = static_cast<const World*>(memory);
    const u32 body_count = count_live_bodies(world);
    const u32 char_count = count_live_characters(world);
    const u32 contact_count = (u32)world->contacts.GetContacts().size();
    const u32 flags = snapshot_flags_get();

    HashStateRecorder rec;
    write_u32(rec, SNAPSHOT_MAGIC);
    write_u32(rec, SNAPSHOT_FORMAT_VERSION);
    write_u64(rec, (u64)JPH_VERSION_ID);
    write_u32(rec, body_count);
    write_u32(rec, char_count);
    write_u32(rec, contact_count);
    write_u32(rec, flags);

    write_topology(world, rec);
    world->system.SaveState(rec, JPH::EStateRecorderState::All);

    for (u32 i = 0; i < (u32)world->characters.size(); ++i) {
        const CharacterSlot& slot = world->characters[i];
        if ((slot.generation & 1U) == 0 || slot.jolt == nullptr) continue;
        write_u32(rec, i);
        write_u32(rec, slot.generation);
        write_f32(rec, slot.shape_height);
        write_f32(rec, slot.shape_radius);
        write_char_state(rec, slot.state, slot.shape_height);
        slot.jolt->SaveState(rec);
    }

    write_contacts(world, rec);
    if (rec.IsFailed()) return false;
    *out_hash = rec.Hash();
    return true;
}

}  // namespace

void snapshot_register(YPHYSICS_PLUGIN* plugin) {
#ifdef JPH_CROSS_PLATFORM_DETERMINISTIC
    plugin->is_deterministic = true;
#else
    plugin->is_deterministic = false;
#endif
    plugin->world_snapshot_save = world_snapshot_save;
    plugin->world_snapshot_restore = world_snapshot_restore;
    plugin->world_snapshot_hash = world_snapshot_hash;
}
