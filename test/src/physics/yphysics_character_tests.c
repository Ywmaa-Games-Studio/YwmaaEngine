#include "yphysics_character_tests.h"

#ifdef YPHYSICS_NONE

void yphysics_character_register_tests(void) {}

#else

#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <math/ymath.h>
#include <physics/yphysics.h>
#include <systems/job_system.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#define STEP (1.0f / 60.0f)
#define DEGREE (Y_PI / 180.0f)

//START Tools

typedef struct COURSE {
    YPHYSICS_WORLD world;
    YPHYS_CHARACTER_HANDLE character;
    YPHYS_CHARACTER_STATE state;
} COURSE;

static const YPHYS_CHARACTER_DESC person = {.height = 1.8f, .radius = 0.3f, .slope_limit = 45.0f * DEGREE, .step_height = 0.3f, .mass = 70.0f, .push_force = 300.0f, .is_solid = true, .user_data = 77};
static const Vector3 gravity = {{{0.0f, -9.81f, 0.0f}}};

static Vector3 vec(f32 x, f32 y, f32 z) {
    return (Vector3){{{x, y, z}}};
}

static f32 ymin(f32 a, f32 b) { return a < b ? a : b; }
static f32 ymax(f32 a, f32 b) { return a > b ? a : b; }

static b8 near_to(f32 a, f32 b, f32 difference) {
    if (yabs(a - b) <= difference) return true;
    printf("%f should be %f\n", (double)b, (double)a);
    return false;
}

static YPHYS_BODY_HANDLE box_add(YPHYSICS_WORLD world, E_YPHYS_BODY_TYPE type, Vector3 middle, Vector3 size, Quaternion rotation, f32 mass) {
    YPHYS_SHAPE_HANDLE shape;
    YPHYS_BODY_HANDLE body = {0};
    const YPHYS_SHAPE_DESC desc = {.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = Vector3_multiply_scalar(size, 0.5f)};
    if (!yphysics_shape_create(world, &desc, &shape)) return body;
    yphysics_body_create(world, &(YPHYS_BODY_DESC){.type = type, .shape = shape, .position = middle, .rotation = rotation, .friction = 0.5f, .mass = mass}, &body);
    yphysics_shape_destroy(world, shape);
    return body;
}

static YPHYS_BODY_HANDLE block_add(const COURSE* course, Vector3 middle, Vector3 size) {
    return box_add(course->world, YPHYS_BODY_TYPE_STATIC, middle, size, (Quaternion){0}, 0.0f);
}

// A floor whose top is at 0, and a person on it.
static b8 course_begin(COURSE* course, Vector3 feet, const YPHYS_CHARACTER_DESC* wanted) {
    *course = (COURSE){0};
    YPHYS_CHARACTER_DESC desc = wanted ? *wanted : person;
    desc.position = feet;
    if (!yphysics_world_create(0, &course->world)) return false;
    block_add(course, vec(0, -1, 0), vec(200, 2, 200));
    return yphysics_character_create(course->world, &desc, &course->character);
}

static void course_end(COURSE* course) {
    yphysics_world_destroy(course->world);
}

static b8 move(COURSE* course, Vector3 velocity) {
    return yphysics_character_move(course->world, course->character, &(YPHYS_CHARACTER_MOVE){.velocity = velocity, .gravity = gravity}, STEP, &course->state);
}

// As a game does: along the ground what it wants, and up what is left.
static b8 walk(COURSE* course, f32 x, f32 z) {
    return move(course, vec(x, course->state.velocity.y, z)) && yphysics_world_step(course->world, STEP, 1) == YPHYSICS_STEP_OK;
}

static b8 walk_for(COURSE* course, u32 steps, f32 x, f32 z) {
    b8 ok = true;
    for (u32 i = 0; i < steps; ++i) ok &= walk(course, x, z);
    return ok;
}

//END Tools

static u8 character_walks_on_flat_ground(void) {
    COURSE course;
    expect_to_be_true(course_begin(&course, vec(0, 1, 0), 0));
    expect_to_be_true(walk(&course, 0, 0));
    expect_to_be_false(course.state.is_on_ground);
    // 1 m takes 0.45 s.
    expect_to_be_true(walk_for(&course, 25, 0, 0) && !course.state.is_on_ground && walk_for(&course, 5, 0, 0));
    expect_to_be_true(course.state.is_on_ground && course.state.ground.generation && near_to(1.0f, course.state.ground_normal.y, 0.001f));
    expect_to_be_true(near_to(0.0f, course.state.position.y, 0.003f) && near_to(0.0f, course.state.ground_position.y, 0.003f) && course.state.velocity.y == 0.0f);
    for (u32 i = 0; i < 120; ++i) {
        const Vector3 before = course.state.position;
        expect_to_be_true(walk(&course, 4, 0) && course.state.is_on_ground);
        expect_to_be_true(near_to(4.0f * STEP, course.state.position.x - before.x, 0.0005f) && near_to(before.y, course.state.position.y, 0.0005f));
    }
    // And stands still at once.
    const Vector3 there = course.state.position;
    expect_to_be_true(walk_for(&course, 600, 0, 0) && memcmp(&there, &course.state.position, sizeof(there)) == 0);
    // A jump of 5 m/s: 1.27 m high, a bit less in steps.
    f32 highest = 0.0f;
    u32 steps = 0;
    expect_to_be_true(move(&course, vec(0, 5, 0)) && !course.state.is_on_ground);
    for (; !course.state.is_on_ground && steps < 200; ++steps) {
        highest = ymax(highest, course.state.position.y);
        walk(&course, 0, 0);
    }
    expect_to_be_true(near_to(1.24f, highest, 0.03f) && near_to(61.0f, (f32)steps, 2.0f));
    course_end(&course);
    return true;
}

static u8 character_climbs_stairs(void) {
    COURSE course;
    expect_to_be_true(course_begin(&course, vec(0, 0, 0), 0));
    // 10 steps of 0.2 m up from x = 2, a landing, and down again from x = 8.
    for (u32 i = 0; i < 10; ++i) block_add(&course, vec(5.0f, 0.1f + 0.2f * (f32)i, 0), vec(6.0f - 0.6f * (f32)i, 0.2f, 4));
    f32 highest = 0.0f, slowest = 1.0f, largest_jump = 0.0f, largest_fall = 0.0f;
    u32 in_air = 0;
    walk_for(&course, 5, 0, 0);
    for (u32 i = 0; i < 400 && course.state.position.x < 9.5f; ++i) {
        const Vector3 before = course.state.position;
        expect_to_be_true(walk(&course, 3, 0));
        in_air += !course.state.is_on_ground;
        slowest = ymin(slowest, (course.state.position.x - before.x) / (3.0f * STEP));
        largest_jump = ymax(largest_jump, course.state.position.y - before.y);
        largest_fall = ymax(largest_fall, before.y - course.state.position.y);
        highest = ymax(highest, course.state.position.y);
    }
    printf("stairs: slowest %.2f, up %.3f, down %.3f, in air %u, highest %.3f\n", (double)slowest, (double)largest_jump, (double)largest_fall, in_air, (double)highest);
    expect_to_be_true(near_to(2.0f, highest, 0.005f) && near_to(0.0f, course.state.position.y, 0.005f));
    expect_should_be(0U, in_air);
    expect_to_be_true(largest_jump < 0.21f && largest_fall < 0.21f && slowest > 0.5f);
    // One that is too high is a wall.
    block_add(&course, vec(12, 0.2f, 0), vec(2, 0.4f, 4));
    expect_to_be_true(walk_for(&course, 120, 3, 0));
    expect_to_be_true(near_to(10.7f, course.state.position.x, 0.01f) && near_to(0.0f, course.state.position.y, 0.005f) && near_to(0.0f, course.state.velocity.x, 0.001f));
    course_end(&course);
    return true;
}

// Its lower edge is at x = 2, and it is 8 m long.
static void ramp_add(const COURSE* course, f32 degrees) {
    const f32 angle = degrees * DEGREE;
    const Vector3 along = vec(ycos(angle), ysin(angle), 0), normal = vec(-ysin(angle), ycos(angle), 0);
    const Vector3 middle = Vector3_add(vec(2, 0, 0), Vector3_sub(Vector3_multiply_scalar(along, 4.0f), Vector3_multiply_scalar(normal, 0.5f)));
    box_add(course->world, YPHYS_BODY_TYPE_STATIC, middle, vec(8, 1, 4), Quaternion_from_axis_angle(vec(0, 0, 1), angle, true), 0.0f);
}

static u8 character_walks_on_slopes(void) {
    COURSE course;
    expect_to_be_true(course_begin(&course, vec(0, 0, 0), 0));
    ramp_add(&course, 40);
    expect_to_be_true(walk_for(&course, 5, 0, 0) && walk_for(&course, 80, 3, 0));
    // As fast across the map as on flat ground, and never in the air.
    for (u32 i = 0; i < 40; ++i) {
        const Vector3 before = course.state.position;
        expect_to_be_true(walk(&course, 3, 0) && course.state.is_on_ground && near_to(3.0f * STEP, course.state.position.x - before.x, 0.001f));
        expect_to_be_true(near_to((course.state.position.x - before.x) * tanf(40 * DEGREE), course.state.position.y - before.y, 0.002f));
    }
    expect_to_be_true(near_to(ycos(40 * DEGREE), course.state.ground_normal.y, 0.001f));
    // Nobody slides while standing.
    Vector3 there = course.state.position;
    expect_to_be_true(walk_for(&course, 600, 0, 0) && near_to(0.0f, Vector3_distance(there, course.state.position), 0.001f) && course.state.is_on_ground);
    for (u32 i = 0; i < 40; ++i) expect_to_be_true(walk(&course, -4, 0) && course.state.is_on_ground);
    course_end(&course);

    // Too steep: it can't go up, and slides down if it was dropped there.
    expect_to_be_true(course_begin(&course, vec(0, 0, 0), 0));
    ramp_add(&course, 55);
    expect_to_be_true(walk_for(&course, 200, 3, 0) && course.state.position.y < 0.1f && course.state.is_on_ground);
    there = course.state.position;
    for (u32 i = 0; i < 100; ++i) {
        expect_to_be_true(walk(&course, 3, 0) && near_to(0.0f, Vector3_distance(there, course.state.position), 0.002f));
    }
    expect_to_be_true(yphysics_character_position_set(course.world, course.character, vec(4.5f, 4.5f, 0)));
    course.state.velocity = vec(0, 0, 0);
    u32 sliding = 0;
    for (u32 i = 0; i < 120; ++i) {
        expect_to_be_true(walk(&course, 0, 0));
        sliding += course.state.is_sliding && !course.state.is_on_ground && course.state.ground.generation;
    }
    expect_to_be_true(sliding > 20 && near_to(0.0f, course.state.position.y, 0.005f) && course.state.is_on_ground && course.state.position.x < 2.5f);
    course_end(&course);
    return true;
}

static u8 character_slides_along_walls(void) {
    COURSE course;
    expect_to_be_true(course_begin(&course, vec(0, 0, 0), 0));
    block_add(&course, vec(3, 2, 0), vec(1, 4, 20));
    expect_to_be_true(walk_for(&course, 60, 4, 3));
    // Its edge is 0.3 m before the wall, which is at 2.5.
    for (u32 i = 0; i < 60; ++i) {
        const Vector3 before = course.state.position;
        expect_to_be_true(walk(&course, 4, 3) && near_to(2.2f, course.state.position.x, 0.002f) && near_to(3 * STEP, course.state.position.z - before.z, 0.001f));
        expect_to_be_true(near_to(0.0f, course.state.velocity.x, 0.001f) && near_to(3.0f, course.state.velocity.z, 0.001f) && course.state.is_on_ground);
    }
    // Into a sharp corner: it stays, without shaking.
    box_add(course.world, YPHYS_BODY_TYPE_STATIC, vec(1.0f, 2, 9), vec(6, 4, 1), Quaternion_from_axis_angle(vec(0, 1, 0), 40 * DEGREE, true), 0.0f);
    expect_to_be_true(walk_for(&course, 200, 4, 3));
    const Vector3 there = course.state.position;
    f32 furthest = 0.0f;
    for (u32 i = 0; i < 120; ++i) {
        expect_to_be_true(walk(&course, 4, 3) && course.state.is_on_ground);
        furthest = ymax(furthest, Vector3_distance(there, course.state.position));
    }
    expect_to_be_true(near_to(0.0f, furthest, 0.002f));
    // A ceiling ends a jump.
    block_add(&course, vec(0, 2.5f, -8), vec(6, 1, 6));
    expect_to_be_true(yphysics_character_position_set(course.world, course.character, vec(0, 0, -8)));
    expect_to_be_true(walk_for(&course, 2, 0, 0) && course.state.is_on_ground && move(&course, vec(0, 5, 0)));
    f32 highest = 0.0f;
    u32 steps = 0;
    for (; !course.state.is_on_ground && steps < 100; ++steps) highest = walk(&course, 0, 0) ? ymax(highest, course.state.position.y) : 100.0f;
    expect_to_be_true(near_to(0.2f, highest, 0.01f) && steps < 20);
    course_end(&course);

    // A dash of 50 m/s: 0.8 m in one step, and the wall is 0.05 m thin.
    expect_to_be_true(course_begin(&course, vec(0, 0, 0), 0));
    block_add(&course, vec(5, 2, 0), vec(0.05f, 4, 20));
    expect_to_be_true(walk_for(&course, 2, 0, 0) && walk_for(&course, 30, 50, 0) && near_to(4.675f, course.state.position.x, 0.005f));
    course_end(&course);
    return true;
}

typedef struct RIDE {
    Vector3 position;
    f32 angle;
} RIDE;

static RIDE ride_at(u32 kind, u32 step) {
    const f32 time = (f32)step * STEP;
    if (kind == 0) return (RIDE){vec(ysin(time) * 8, 2, ycos(time * 0.7f) * 5), 0};
    if (kind == 1) return (RIDE){vec(0, 2, 0), time * 1.5f};
    if (kind == 2) return (RIDE){vec(0, 4 + ysin(time * 2) * 1.5f, 0), 0};
    return (RIDE){vec(ysin(time) * 8, 4 + ysin(time * 1.3f), 0), time};
}

static Vector3 seen_from(RIDE ride, Vector3 position) {
    const Vector3 from = Vector3_sub(position, ride.position);
    return vec(from.x * ycos(ride.angle) - from.z * ysin(ride.angle), from.y, from.x * ysin(ride.angle) + from.z * ycos(ride.angle));
}

static u8 character_rides_platforms(void) {
    // Sideways, turning, up and down, and all together, for a minute.
    for (u32 kind = 0; kind < 4; ++kind) {
        COURSE course;
        RIDE ride = ride_at(kind, 0);
        expect_to_be_true(course_begin(&course, Vector3_add(ride.position, vec(1.5f, 0.25f, 1.0f)), 0));
        const YPHYS_BODY_HANDLE platform = box_add(course.world, YPHYS_BODY_TYPE_KINEMATIC, ride.position, vec(6, 0.5f, 6), (Quaternion){0}, 0.0f);
        Vector3 there = {0};
        f32 furthest = 0.0f, turned = 0.0f, turned_wanted = 0.0f;
        for (u32 i = 1; i <= 3600; ++i) {
            const RIDE before = ride;
            ride = ride_at(kind, i);
            yphysics_body_move_to(course.world, platform, ride.position, Quaternion_from_axis_angle(vec(0, 1, 0), ride.angle, true), STEP);
            // Every 10 s a jump: it lands where it was, but for the turning.
            if (i % 600 == 300) course.state.velocity.y = 4.0f;
            expect_to_be_true(walk(&course, 0, 0));
            if (i < 5) continue;
            const Vector3 now = seen_from(ride, course.state.position);
            if (i == 5) there = now;
            if (kind % 2 == 0) furthest = ymax(furthest, Vector3_distance(vec(there.x, 0, there.z), vec(now.x, 0, now.z)));
            else if (i < 300) furthest = ymax(furthest, Vector3_distance(there, now));
            if (i > 5 && i < 300) {
                expect_to_be_true(course.state.is_on_ground);
                turned += course.state.turn;
                turned_wanted += ride.angle - before.angle;
            }
        }
        printf("platform %u: furthest %.5f m\n", kind, (double)furthest);
        // The sideways one speeds up and slows down while it is in the air.
        expect_to_be_true(kind == 0 ? furthest < 4.0f : furthest < 0.003f);
        expect_to_be_true(near_to(turned_wanted, turned, 0.001f));
        course_end(&course);
    }
    // Without jumps, a minute of sideways and turning.
    for (u32 kind = 0; kind < 4; kind += 3) {
        COURSE course;
        RIDE ride = ride_at(kind, 0);
        expect_to_be_true(course_begin(&course, Vector3_add(ride.position, vec(1.5f, 0.25f, 1.0f)), 0));
        const YPHYS_BODY_HANDLE platform = box_add(course.world, YPHYS_BODY_TYPE_KINEMATIC, ride.position, vec(6, 0.5f, 6), (Quaternion){0}, 0.0f);
        Vector3 there = {0};
        for (u32 i = 1; i <= 3600; ++i) {
            ride = ride_at(kind, i);
            yphysics_body_move_to(course.world, platform, ride.position, Quaternion_from_axis_angle(vec(0, 1, 0), ride.angle, true), STEP);
            expect_to_be_true(walk(&course, 0, 0));
            if (i == 5) there = seen_from(ride, course.state.position);
        }
        const f32 drift = Vector3_distance(there, seen_from(ride, course.state.position));
        printf("platform %u: %.5f m after a minute\n", kind, (double)drift);
        expect_to_be_true(drift < 0.003f);
        course_end(&course);
    }
    // It keeps the speed of what it jumps from, until it lands.
    COURSE course;
    expect_to_be_true(course_begin(&course, vec(0, 1, 0), 0));
    const YPHYS_BODY_HANDLE train = box_add(course.world, YPHYS_BODY_TYPE_KINEMATIC, vec(0, 0.5f, 0), vec(4, 1, 4), (Quaternion){0}, 0.0f);
    for (u32 i = 1; i <= 120; ++i) {
        yphysics_body_move_to(course.world, train, vec((f32)i * STEP * 10, 0.5f, 0), (Quaternion){0}, STEP);
        if (i == 60) course.state.velocity.y = 4.0f;
        expect_to_be_true(walk(&course, 0, i < 60 ? 0 : 3));
        if (i > 2) expect_to_be_true(near_to((f32)i * STEP * 10, course.state.position.x, 0.4f));
        if (i == 80) expect_to_be_true(!course.state.is_on_ground && near_to(10.0f, course.state.carried_velocity.x, 0.01f) && near_to(0.0f, course.state.velocity.x, 0.01f));
    }
    // It left the train sideways. Now nothing moves it.
    expect_to_be_true(walk_for(&course, 60, 0, 0));
    const Vector3 there = course.state.position;
    expect_to_be_true(course.state.is_on_ground && walk_for(&course, 10, 0, 0) && near_to(there.x, course.state.position.x, 0.0001f));
    course_end(&course);
    return true;
}

static u8 character_crouches(void) {
    COURSE course;
    expect_to_be_true(course_begin(&course, vec(0, 0, 0), 0));
    // 1.2 m of room below it.
    block_add(&course, vec(5, 2.2f, 0), vec(4, 2, 4));
    expect_to_be_true(walk_for(&course, 120, 3, 0) && near_to(2.7f, course.state.position.x, 0.01f) && near_to(1.8f, course.state.height, 0.0001f));
    YPHYS_CHARACTER_DESC small = person;
    small.height = 1.1f;
    expect_to_be_true(yphysics_character_settings_set(course.world, course.character, &small));
    expect_to_be_true(walk_for(&course, 40, 3, 0) && near_to(1.1f, course.state.height, 0.0001f) && course.state.position.x > 4.5f && near_to(0.0f, course.state.position.y, 0.003f));
    // It wants to stand up, and does so outside.
    expect_to_be_true(yphysics_character_settings_set(course.world, course.character, &person));
    expect_to_be_true(walk_for(&course, 30, 0, 0) && near_to(1.1f, course.state.height, 0.0001f) && course.state.is_on_ground);
    expect_to_be_true(walk_for(&course, 120, 3, 0) && near_to(1.8f, course.state.height, 0.0001f) && course.state.position.x > 7.0f && course.state.is_on_ground);
    course_end(&course);
    return true;
}

static f32 body_x(const COURSE* course, YPHYS_BODY_HANDLE body) {
    YPHYS_BODY_STATE state;
    return yphysics_body_state_get(course->world, body, &state) ? state.position.x : NAN;
}

static u8 character_pushes_and_is_stopped(void) {
    COURSE course;
    expect_to_be_true(course_begin(&course, vec(0, 0, 0), 0));
    const YPHYS_BODY_HANDLE light = box_add(course.world, YPHYS_BODY_TYPE_DYNAMIC, vec(2, 0.5f, 0), vec(1, 1, 1), (Quaternion){0}, 20.0f);
    expect_to_be_true(walk_for(&course, 180, 2, 0) && body_x(&course, light) > 3.5f && course.state.position.x > 2.5f);
    const YPHYS_BODY_HANDLE heavy = box_add(course.world, YPHYS_BODY_TYPE_DYNAMIC, vec(0, 0.5f, 10), vec(1, 1, 1), (Quaternion){0}, 2000.0f);
    expect_to_be_true(yphysics_character_position_set(course.world, course.character, vec(-2, 0, 10)));
    expect_to_be_true(walk_for(&course, 180, 2, 0) && near_to(0.0f, body_x(&course, heavy), 0.01f) && near_to(-0.8f, course.state.position.x, 0.02f));
    // Without push_force, a light one is like a wall, and sleeps.
    YPHYS_CHARACTER_DESC gentle = person;
    gentle.push_force = 0.0f;
    expect_to_be_true(yphysics_character_settings_set(course.world, course.character, &gentle));
    const YPHYS_BODY_HANDLE cup = box_add(course.world, YPHYS_BODY_TYPE_DYNAMIC, vec(0, 0.5f, 20), vec(1, 1, 1), (Quaternion){0}, 1.0f);
    expect_to_be_true(yphysics_character_position_set(course.world, course.character, vec(-2, 0, 20)));
    expect_to_be_true(walk_for(&course, 240, 2, 0) && near_to(0.0f, body_x(&course, cup), 0.01f) && near_to(-0.8f, course.state.position.x, 0.02f));
    YPHYS_BODY_STATE state;
    expect_to_be_true(yphysics_body_state_get(course.world, cup, &state) && !state.is_awake);
    // Its weight tips a plank that lies over an edge.
    block_add(&course, vec(0, 1, 40), vec(1, 2, 2));
    const YPHYS_BODY_HANDLE plank = box_add(course.world, YPHYS_BODY_TYPE_DYNAMIC, vec(0, 2.05f, 40), vec(4, 0.1f, 1), (Quaternion){0}, 10.0f);
    expect_to_be_true(yphysics_character_position_set(course.world, course.character, vec(1.5f, 2.15f, 40)));
    course.state.velocity = vec(0, 0, 0);
    expect_to_be_true(walk_for(&course, 60, 0, 0) && yphysics_body_state_get(course.world, plank, &state) && yabs(state.rotation.z) > 0.1f);
    // A box falls on its head, and doesn't go through.
    expect_to_be_true(yphysics_character_position_set(course.world, course.character, vec(0, 0, 60)));
    const YPHYS_BODY_HANDLE hat = box_add(course.world, YPHYS_BODY_TYPE_DYNAMIC, vec(0, 4, 60), vec(1, 0.2f, 1), (Quaternion){0}, 5.0f);
    expect_to_be_true(walk_for(&course, 90, 0, 0) && yphysics_body_state_get(course.world, hat, &state) && near_to(1.9f, state.position.y, 0.05f));
    course_end(&course);
    return true;
}

static u8 character_is_noticed(void) {
    COURSE course;
    expect_to_be_true(course_begin(&course, vec(0, 0, 0), 0));
    YPHYS_BODY_HANDLE body;
    YPHYS_HIT hit;
    expect_to_be_true(yphysics_character_body_get(course.world, course.character, &body) && yphysics_body_is_valid(course.world, body));
    YPHYS_SHAPE_HANDLE cube;
    YPHYS_BODY_HANDLE area;
    expect_to_be_true(yphysics_shape_create(course.world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = vec(1, 1, 1)}, &cube));
    expect_to_be_true(yphysics_body_create(course.world, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_KINEMATIC, .shape = cube, .position = vec(3, 1, 0), .is_sensor = true, .user_data = 5}, &area));
    const YPHYS_CONTACT* contacts;
    for (u32 pass = 0; pass < 2; ++pass) {
        const b8 is_solid = pass == 0;
        YPHYS_CHARACTER_DESC desc = person;
        desc.is_solid = is_solid;
        expect_to_be_true(yphysics_character_settings_set(course.world, course.character, &desc));
        expect_to_be_true(yphysics_character_position_set(course.world, course.character, vec(0, 0, 0)));
        expect_to_be_true(walk_for(&course, 3, 0, 0));
        expect_should_be(0U, yphysics_contacts_get(course.world, &contacts));
        // Rays find it only if it is solid, also those that look for sensors.
        const YPHYS_QUERY_FILTER with_sensors = {.hits_sensors = true};
        expect_to_be_true(yphysics_ray_cast(course.world, vec(-5, 1, 0), vec(1, 0, 0), 5.5f, &with_sensors, &hit, 1) == (is_solid ? 1U : 0U));
        if (is_solid) {
            expect_to_be_true(hit.user_data == 77 && hit.body.index == body.index && near_to(4.72f, hit.distance, 0.01f));
            expect_should_be(0U, yphysics_ray_cast(course.world, vec(-5, 1, 0), vec(1, 0, 0), 5.5f, &(YPHYS_QUERY_FILTER){.ignored = &body, .ignored_count = 1}, &hit, 1));
        }
        // It goes through the sensor as if nothing was there.
        expect_to_be_true(walk_for(&course, 60, 3, 0) && near_to(3.0f, course.state.position.x, 0.2f));
        expect_should_be(1U, yphysics_contacts_get(course.world, &contacts));
        expect_to_be_true(contacts[0].user_data_a + contacts[0].user_data_b == 82);
        // Bodies fall through one that isn't solid.
        const YPHYS_BODY_HANDLE ball = box_add(course.world, YPHYS_BODY_TYPE_DYNAMIC, vec(course.state.position.x, 2.5f, 0), vec(0.2f, 0.2f, 0.2f), (Quaternion){0}, 1.0f);
        YPHYS_BODY_STATE state;
        expect_to_be_true(walk_for(&course, 25, 0, 0) && yphysics_body_state_get(course.world, ball, &state) && (is_solid ? state.position.y > 1.7f : state.position.y < 1.7f));
        yphysics_body_destroy(course.world, ball);
    }
    // The body can't be moved or destroyed by others.
    expect_to_be_false(yphysics_body_destroy(course.world, body) || yphysics_body_transform_set(course.world, body, vec(9, 9, 9), (Quaternion){0}) || yphysics_body_layers_set(course.world, body, 1, 1) || yphysics_body_velocity_set(course.world, body, vec(1, 0, 0), vec(0, 0, 0)));
    expect_to_be_true(yphysics_character_destroy(course.world, course.character) && !yphysics_body_is_valid(course.world, body) && !yphysics_character_is_valid(course.world, course.character));
    expect_to_be_false(yphysics_character_destroy(course.world, course.character) || move(&course, vec(0, 0, 0)) || yphysics_character_state_get(course.world, course.character, &course.state));
    yphysics_world_step(course.world, STEP, 1);
    expect_should_be(0U, yphysics_contacts_get(course.world, &contacts));
    course_end(&course);

    // Two of them block each other, unless their masks say otherwise.
    for (u32 pass = 0; pass < 2; ++pass) {
        YPHYS_CHARACTER_DESC desc = person;
        desc.has_layers = true;
        desc.layer = 2;
        desc.mask = pass ? 1 : 3;
        expect_to_be_true(course_begin(&course, vec(0, 0, 0), &desc));
        desc.position = vec(3, 0, 0);
        YPHYS_CHARACTER_HANDLE other;
        YPHYS_CHARACTER_STATE other_state;
        expect_to_be_true(yphysics_character_create(course.world, &desc, &other));
        for (u32 i = 0; i < 120; ++i) {
            expect_to_be_true(yphysics_character_move(course.world, other, &(YPHYS_CHARACTER_MOVE){.gravity = gravity}, STEP, &other_state) && walk(&course, 3, 0));
        }
        expect_to_be_true(near_to(3.0f, other_state.position.x, 0.001f) && near_to(pass ? 6.0f : 2.4f, course.state.position.x, 0.03f));
        course_end(&course);
    }
    return true;
}

static u8 character_gets_out_and_floats(void) {
    COURSE course;
    // It starts 0.2 m inside of a wall and 0.1 m in the floor.
    expect_to_be_true(course_begin(&course, vec(0.9f, -0.1f, 0), 0));
    block_add(&course, vec(2, 2, 0), vec(2, 4, 4));
    expect_to_be_true(walk_for(&course, 30, 0, 0) && near_to(0.7f, course.state.position.x, 0.005f) && near_to(0.0f, course.state.position.y, 0.005f) && course.state.is_on_ground);
    // Ignored, the wall isn't there.
    const YPHYS_BODY_HANDLE wall = block_add(&course, vec(-3, 2, 0), vec(1, 4, 4));
    for (u32 i = 0; i < 120; ++i) {
        const YPHYS_CHARACTER_MOVE through = {.velocity = vec(-3, 0, 0), .gravity = gravity, .ignored = &wall, .ignored_count = 1};
        expect_to_be_true(yphysics_character_move(course.world, course.character, &through, STEP, &course.state));
    }
    expect_to_be_true(near_to(-5.3f, course.state.position.x, 0.02f));
    // Flying: in all directions, down to the floor and along it.
    YPHYS_CHARACTER_MOVE fly = {.velocity = vec(0, 2, 1), .gravity = gravity, .is_floating = true};
    for (u32 i = 0; i < 60; ++i) expect_to_be_true(yphysics_character_move(course.world, course.character, &fly, STEP, &course.state));
    expect_to_be_true(near_to(2.0f, course.state.position.y, 0.01f) && near_to(1.0f, course.state.position.z, 0.01f) && !course.state.is_on_ground && near_to(2.0f, course.state.velocity.y, 0.001f));
    fly.velocity = vec(0, -2, 1);
    for (u32 i = 0; i < 120; ++i) expect_to_be_true(yphysics_character_move(course.world, course.character, &fly, STEP, &course.state));
    expect_to_be_true(near_to(0.0f, course.state.position.y, 0.005f) && near_to(3.0f, course.state.position.z, 0.02f) && !course.state.is_on_ground && near_to(0.0f, course.state.velocity.y, 0.001f));
    course_end(&course);

    // Up is where its head is: on a wall as on a floor.
    YPHYS_CHARACTER_DESC spider = person;
    spider.up = vec(-1, 0, 0);
    expect_to_be_true(course_begin(&course, vec(1.5f, 5, 0), &spider));
    block_add(&course, vec(3, 5, 0), vec(2, 20, 20));
    const Vector3 pull = vec(9.81f, 0, 0);
    for (u32 i = 0; i < 120; ++i) {
        const YPHYS_CHARACTER_MOVE climb = {.velocity = vec(course.state.velocity.x, 2, 0), .gravity = pull};
        expect_to_be_true(yphysics_character_move(course.world, course.character, &climb, STEP, &course.state));
    }
    expect_to_be_true(course.state.is_on_ground && near_to(2.0f, course.state.position.x, 0.005f) && near_to(9.0f, course.state.position.y, 0.05f));
    YPHYS_HIT hit;
    expect_to_be_true(yphysics_ray_cast(course.world, vec(0.3f, 20, 0), vec(0, -1, 0), 20, 0, &hit, 1) == 1 && hit.user_data == 77);
    course_end(&course);
    return true;
}

// Triangles that are one flat floor, in two heights that differ by rounding only: no edge between them may stop it.
static u8 character_doesnt_stumble_on_meshes(void) {
    COURSE course;
    enum { CELLS = 20 };
    static Vector3 points[(CELLS + 1) * (CELLS + 1)];
    static u32 indices[CELLS * CELLS * 6];
    u32 count = 0;
    for (u32 z = 0; z <= CELLS; ++z) {
        for (u32 x = 0; x <= CELLS; ++x) {
            points[z * (CELLS + 1) + x] = vec((f32)x * 0.5f - 1.0f, 1.0f + (f32)((x * 7 + z * 3) % 5) * 0.00001f, (f32)z * 0.5f - 5.0f);
            if (x == CELLS || z == CELLS) continue;
            const u32 at = z * (CELLS + 1) + x, next = at + CELLS + 1;
            const u32 corners[6] = {at, next, next + 1, at, next + 1, at + 1};
            for (u32 i = 0; i < 6; ++i) indices[count++] = corners[i];
        }
    }
    expect_to_be_true(course_begin(&course, vec(0, 1, 0), 0));
    YPHYS_SHAPE_HANDLE mesh;
    YPHYS_BODY_HANDLE body;
    expect_to_be_true(yphysics_shape_create(course.world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_MESH, .points = points, .point_count = (CELLS + 1) * (CELLS + 1), .indices = indices, .index_count = count}, &mesh));
    expect_to_be_true(yphysics_body_create(course.world, &(YPHYS_BODY_DESC){.shape = mesh}, &body) && walk_for(&course, 5, 0, 0));
    for (u32 i = 0; i < 100; ++i) {
        const Vector3 before = course.state.position;
        expect_to_be_true(walk(&course, 4, 1) && course.state.is_on_ground);
        expect_to_be_true(near_to(4 * STEP, course.state.position.x - before.x, 0.0005f) && near_to(1.0f, course.state.position.y, 0.001f));
    }
    course_end(&course);
    return true;
}

// A bit of everything: stairs, a slope, a turning platform, boxes and jumps.
static YPHYS_BODY_HANDLE mixed_begin(COURSE* course, b8 single_threaded) {
    *course = (COURSE){0};
    YPHYS_BODY_HANDLE none = {0};
    if (!yphysics_world_create(&(YPHYSICS_WORLD_CONFIG){.single_threaded = single_threaded}, &course->world)) return none;
    block_add(course, vec(0, -1, 0), vec(200, 2, 200));
    ramp_add(course, 30);
    for (u32 i = 0; i < 5; ++i) block_add(course, vec(-3.0f - 0.15f * (f32)i, 0.1f + 0.2f * (f32)i, 0), vec(3.0f - 0.3f * (f32)i, 0.2f, 8));
    for (u32 i = 0; i < 40; ++i) box_add(course->world, YPHYS_BODY_TYPE_DYNAMIC, vec((f32)(i % 5) - 2, 0.5f + (f32)(i / 20), 4.0f + (f32)(i / 5 % 4)), vec(0.8f, 0.8f, 0.8f), (Quaternion){0}, 15.0f);
    YPHYS_CHARACTER_DESC desc = person;
    desc.position = vec(0, 0, 0);
    yphysics_character_create(course->world, &desc, &course->character);
    return box_add(course->world, YPHYS_BODY_TYPE_KINEMATIC, vec(0, 0.1f, -5), vec(4, 0.2f, 4), (Quaternion){0}, 0.0f);
}

static Vector3 mixed_velocity(const COURSE* course, u32 i) {
    const f32 angle = (f32)(i / 40) * 2.4f;
    return vec(ycos(angle) * 5, i % 70 == 69 ? 5.0f : course->state.velocity.y, ysin(angle) * 5);
}

static void mixed_step(COURSE* course, YPHYS_BODY_HANDLE platform, u32 i) {
    yphysics_body_move_to(course->world, platform, vec(ysin((f32)i * STEP), 0.1f, -5), Quaternion_from_axis_angle(vec(0, 1, 0), (f32)i * STEP, true), STEP);
    move(course, mixed_velocity(course, i));
    yphysics_world_step(course->world, STEP, 1);
}

static u8 character_does_the_same_again(void) {
    // With jobs and without.
    JOB_SYSTEM_CONFIG config = {.max_job_thread_count = 5, .frame_worker_count = 4, .io_worker_count = 1};
    u64 size = 0;
    expect_to_be_true(job_system_init(&size, 0, &config));
    void* jobs = yallocate_aligned(size, 64, MEMORY_TAG_JOB);
    expect_to_be_true(jobs && job_system_init(&size, jobs, &config));
    COURSE with, without;
    const YPHYS_BODY_HANDLE platform = mixed_begin(&with, false), other = mixed_begin(&without, true);
    f32 travelled = 0.0f;
    for (u32 i = 0; i < 900; ++i) {
        const Vector3 before = with.state.position;
        mixed_step(&with, platform, i);
        mixed_step(&without, other, i);
        travelled += Vector3_distance(before, with.state.position);
        if (memcmp(&with.state, &without.state, sizeof(with.state)) != 0) {
            printf("not the same in step %u\n", i);
            return false;
        }
    }
    expect_to_be_true(travelled > 30.0f);
    job_system_shutdown(jobs);
    yfree(jobs);

    // Back to where it was, and the same moves again, while the world stands still. That is what predicting a player needs.
    for (u32 round = 0; round < 40; ++round) {
        const YPHYS_CHARACTER_STATE start = without.state;
        YPHYS_CHARACTER_STATE first[8];
        for (u32 pass = 0; pass < 2; ++pass) {
            expect_to_be_true(yphysics_character_state_set(without.world, without.character, &start));
            without.state = start;
            for (u32 i = 0; i < 8; ++i) {
                expect_to_be_true(move(&without, mixed_velocity(&without, 900 + round * 20 + i)));
                if (pass == 0) first[i] = without.state;
                else if (Vector3_distance(first[i].position, without.state.position) > 0.0f || Vector3_distance(first[i].velocity, without.state.velocity) > 0.0f || first[i].is_on_ground != without.state.is_on_ground) {
                    printf("round %u, move %u: %.6f m away\n", round, i, (double)Vector3_distance(first[i].position, without.state.position));
                    return false;
                }
            }
        }
        // Pushing woke the boxes: they go on.
        for (u32 i = 0; i < 20; ++i) mixed_step(&without, other, 900 + round * 20 + i);
    }
    course_end(&with);
    course_end(&without);
    return true;
}

static u8 character_refuses_wrong_input(void) {
    COURSE course;
    expect_to_be_true(course_begin(&course, vec(0, 0, 0), 0));
    YPHYS_CHARACTER_HANDLE other;
    YPHYS_CHARACTER_DESC wrong = person;
    wrong.height = NAN;
    expect_to_be_false(yphysics_character_create(course.world, &wrong, &other) || yphysics_character_settings_set(course.world, course.character, &wrong));
    expect_should_be(0U, other.generation);
    expect_to_be_false(yphysics_character_move(course.world, course.character, &(YPHYS_CHARACTER_MOVE){.velocity = vec(0, NAN, 0)}, STEP, 0));
    expect_to_be_false(yphysics_character_move(course.world, course.character, &(YPHYS_CHARACTER_MOVE){0}, 0.0f, 0) || yphysics_character_position_set(course.world, course.character, vec(INFINITY, 0, 0)));
    // Sizes that make no capsule are a ball, and as small as it can be.
    wrong = person;
    wrong.height = 0.0f;
    wrong.radius = 0.0f;
    wrong.position = vec(5, 0, 0);
    YPHYS_CHARACTER_STATE state;
    expect_to_be_true(yphysics_character_create(course.world, &wrong, &other) && yphysics_character_state_get(course.world, other, &state) && near_to(0.1f, state.height, 0.0001f));
    course_end(&course);
    // A full world. The floor is one of them.
    course = (COURSE){0};
    expect_to_be_true(yphysics_world_create(&(YPHYSICS_WORLD_CONFIG){.max_bodies = 8}, &course.world));
    YPHYS_CHARACTER_HANDLE last = {0};
    u32 count = 0;
    while (count < 20 && yphysics_character_create(course.world, &person, &other)) last = other, ++count;
    expect_should_be(8U, count);
    expect_to_be_true(yphysics_character_destroy(course.world, last) && yphysics_character_create(course.world, &person, &other) && !yphysics_character_is_valid(course.world, last));
    course_end(&course);
    return true;
}

void yphysics_character_register_tests(void) {
    test_manager_register_test(character_walks_on_flat_ground, "Characters: fall, walk, stand and jump");
    test_manager_register_test(character_climbs_stairs, "Characters: stairs up and down");
    test_manager_register_test(character_walks_on_slopes, "Characters: slopes, and those that are too steep");
    test_manager_register_test(character_slides_along_walls, "Characters: walls, corners, ceilings and a fast dash");
    test_manager_register_test(character_rides_platforms, "Characters: ride on platforms without drifting");
    test_manager_register_test(character_crouches, "Characters: crouch, and stand up only where there is room");
    test_manager_register_test(character_pushes_and_is_stopped, "Characters: push, and stand on, dynamic bodies");
    test_manager_register_test(character_is_noticed, "Characters: noticed by sensors, rays, bodies and each other");
    test_manager_register_test(character_gets_out_and_floats, "Characters: get out of walls, fly, and walk on walls");
    test_manager_register_test(character_doesnt_stumble_on_meshes, "Characters: don't stumble over the edges in a mesh");
    test_manager_register_test(character_does_the_same_again, "Characters: the same with and without jobs, and when moves are replayed");
    test_manager_register_test(character_refuses_wrong_input, "Characters: wrong input and full worlds are refused");
}

#endif
