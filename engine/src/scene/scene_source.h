#pragma once
// Scene files as they are kept in a tree: read once, with everything resolved, so that many copies only have to be
// spawned, and so that saving can tell what is different. Only for the files in this folder.
//
// A SCENE_SOURCE is a file. Its PROTO is the scene in it, together with the scenes that this one refers to: all entities in
// the order of the tree, with their values. Every spawned copy of a file has a SCENE_SCOPE, and each entity knows its scope
// and its ID there. If the scene of a file is an instance of another one, its first entity is the first one of both, and
// belongs to the innermost scope.

#include "scene_text.h"
#include "scene_tree.h"
#include "yworld_internal.h"

// ---- Memory that is given back at once ----

typedef struct SCENE_BLOCK {
    struct SCENE_BLOCK* next;
    u64 size;
    b8 is_engine;  // From the engine's heap.
} SCENE_BLOCK;

typedef struct SCENE_MEMORY {
    ECS_MEMORY* world;  // 0: the engine's heap.
    SCENE_BLOCK* blocks;
    u8* next;
    u64 left;
    u64 block_size;
    b8 is_out;  // The world had no memory, so all of it has to be given up. What was asked for was still there.
} SCENE_MEMORY;

// Zeros. Never 0.
void* scene_memory_get(SCENE_MEMORY* memory, u64 size, u64 alignment);
void scene_memory_free(SCENE_MEMORY* memory);

// ---- Scenes that can be spawned ----

#define NO_PLACE 0xFFFFFFFFU

typedef struct PROTO_COMPONENT {
    COMPONENT_ID component;
    b8 has_handles;     // ENTITY_HANDLEs in it have an index in the PROTO, and generation 1.
    b8 is_own;          // While the PROTO is made: not in the memory of a file that this one refers to.
    const void* value;  // 0 for tags.
} PROTO_COMPONENT;

typedef struct PROTO_ENTITY {
    u32 scope;   // The innermost one, as an index.
    u32 id;      // There. 0: it had none, or that of another one.
    u32 parent;  // Before this one. NO_PLACE for the first.
    u32 component_count;
    const PROTO_COMPONENT* components;
    const char* kept;  // What this file knows of it besides that, as in SCENE_ENTITY_COMP. 0: nothing.
    u32 kept_size;
} PROTO_ENTITY;

typedef struct PROTO_SCOPE {
    struct SCENE_SOURCE* source;  // 0 for the first one, if it isn't a file.
    ASSET_ID asset;               // What the file above names. Can be a part of a model.
    u32 parent;                   // The first one, which is this file, is its own.
    u32 id_in_parent;             // Of the instance.
    u32 root;                     // NO_PLACE if it was removed.
} PROTO_SCOPE;

typedef struct PROTO {
    PROTO_ENTITY* entities;
    u32 entity_count;
    PROTO_SCOPE* scopes;
    u32 scope_count;
    MAP places;  // From keys (see below) to places + 1. Made when it is needed. In the source's memory.
} PROTO;

typedef struct SCENE_SOURCE {
    struct SCENE_SOURCE* next;
    u32 refs;
    const char* path;
    u32 path_size;
    ASSET_ID id;
    b8 is_model;
    b8 is_kept;         // In the tree's list.
    b8 is_loading;      // To notice circles.
    u32 depth;          // Of scenes in it. 1: none.
    u32 failed_in;      // The load in which it couldn't be read, so that it isn't tried for each instance.
    u32 incomplete_in;  // The load in which something that it refers to couldn't be read. The next one tries again.

    char* bytes;  // The file, for when component types change.
    u64 bytes_size;
    b8 is_ready;
    u32 registrations;  // Of component types, when the rest was made.
    SCENE_MEMORY memory;
    PROTO proto;
    const char* text;  // The document without its entities.
    u32 text_size;
    struct SCENE_SOURCE** used;  // The files in it, in the world's memory. The proto has pointers into theirs.
    u32 used_count;
    u32 used_capacity;
} SCENE_SOURCE;

typedef struct SCENE_SOURCES {
    SCENE_SOURCE* first;
    u32 load;    // Counts them.
    u32 stamp;   // The same for looking at a document.
    u32 serial;  // The last SCENE_SCOPE's.
    u32 loading_count;  // Files that are read right now, each because of the one before.
} SCENE_SOURCES;

// The ID of the asset with this path. ASSET_ID_NONE if nobody knows.
ASSET_ID scene_path_id(const char* path);
// The one that the tree has, or a new one, which isn't read yet. Referenced for the caller. 0 without memory.
SCENE_SOURCE* scene_source_get(SCENE_TREE* tree, const char* path, ASSET_ID id);
// Reads it if that has to be. False with an error in the log. Always before using what is in it.
b8 scene_source_ready(SCENE_TREE* tree, SCENE_SOURCE* source);
void scene_source_release(SCENE_TREE* tree, SCENE_SOURCE* source);
// The next scene_source_get makes a new one. Also for all files that this one is in.
void scene_source_forget(SCENE_TREE* tree, const char* path);
// Whether it is a file with this path or ID, or that one is in it. The path can be 0.
b8 scene_source_uses(const SCENE_SOURCE* source, const char* path, ASSET_ID id);

// scene_read.c: makes everything from `memory` on, except the bytes. False with an error in the log.
b8 scene_source_make(SCENE_TREE* tree, SCENE_SOURCE* source, YTEXT* text, const char* source_name);

// ---- Spawned scenes ----

// Referenced by its entities and by the scopes in it.
typedef struct SCENE_SCOPE {
    struct SCENE_SCOPE* parent;  // 0: nothing above it was loaded or saved.
    SCENE_SOURCE* source;        // 0: not a file that others can refer to.
    ENTITY_HANDLE root;          // Can be gone.
    ASSET_ID id;                 // Of the file. For an instance of a model's part, that of the part.
    u32 refs;
    u32 serial;        // No other one has had it.
    u32 id_in_parent;  // 0: none yet.
    u32 type_count;    // Component types when it was spawned.
    u32 number;        // Which one it is in a file that has to contain all of it. 0: never saved there.
    char* text;        // The document without its entities. 0: that of the source.
    u32 text_size;
    // While somebody looks at a document (SCENE_DOCUMENT).
    u32 stamp;
    u32 index;
    b8 is_inside;
    b8 is_instance;
    u32 instance;
} SCENE_SCOPE;

// "SceneEntity"
typedef struct SCENE_ENTITY_COMP {
    // What values can't tell: a small document in the world's memory. [entity]: attributes and components that aren't
    // understood. [fields]: those of components that are there. [overrides]: what is different from the base on purpose,
    // { Transform = { position = true } }, or false for a component that was removed. [lost]: what the file has for
    // entities that aren't there. 0: nothing.
    char* kept;
    u32 kept_size;
    u32 kept_serial;  // Of the scope whose file `kept` is about. Also without one.
    u32 id;           // Unique in its file. 0: none yet.
    SCENE_SCOPE* scope;
} SCENE_ENTITY_COMP;

SCENE_SCOPE* scene_scope_create(SCENE_TREE* tree, SCENE_SCOPE* parent, SCENE_SOURCE* source, ENTITY_HANDLE root);
void scene_scope_release(SCENE_TREE* tree, SCENE_SCOPE* scope);
void scene_scope_parent_set(SCENE_TREE* tree, SCENE_SCOPE* scope, SCENE_SCOPE* parent);
void scene_scope_source_set(SCENE_TREE* tree, SCENE_SCOPE* scope, SCENE_SOURCE* source);
// The outermost file that the entity is the first one of. Models aren't files of scenes. 0: none.
SCENE_SCOPE* scene_scope_of_root(const SCENE_TREE* tree, ENTITY_HANDLE root);
// The same, and a new one if there is none, which is where the entity was before. 0 without memory.
SCENE_SCOPE* scene_scope_of_root_ensure(SCENE_TREE* tree, ENTITY_HANDLE root);
// Adds what an entity needs for it if it isn't there. Pointers to components aren't valid afterwards. 0 without memory.
SCENE_ENTITY_COMP* scene_entity_ensure(SCENE_TREE* tree, ENTITY_HANDLE entity);
void scene_entity_scope_set(SCENE_TREE* tree, SCENE_ENTITY_COMP* entity, SCENE_SCOPE* scope, u32 id);

// ---- Which entity is which ----
// An entity's IDs on the way from a file to it, as one number: the same for the entities of a PROTO and spawned ones.

u64 scene_key_of_proto(const PROTO* proto, u32 place);
// 0 if the entity isn't in this scope.
u64 scene_key_of_entity(const SCENE_ENTITY_COMP* scene_entity, ENTITY_HANDLE entity, const SCENE_SCOPE* scope);
// Of "7/3". 0 if there can't be one.
u64 scene_key_of_path(const char* path);
// NO_PLACE if there is none.
u32 scene_proto_find(SCENE_SOURCE* source, u64 key);
// "7/3", in the file of the PROTO.
void scene_path_of_proto(const PROTO* proto, u32 place, char out_path[SCENE_PATH_SIZE]);
const PROTO_COMPONENT* scene_proto_component(const PROTO_ENTITY* entity, COMPONENT_ID component);

// ---- An entity and everything below it, as one file ----

typedef struct SCENE_DOCUMENT {
    SCENE_TREE* tree;
    ENTITY_HANDLE root;
    SCENE_SCOPE* scope;  // The file. 0: it never was one.
    u32 stamp;
    u32 scope_count;
} SCENE_DOCUMENT;

SCENE_DOCUMENT scene_document_begin(SCENE_TREE* tree, ENTITY_HANDLE root, SCENE_SCOPE* scope);
// Fills what a scope has for this document. Its index is above 0, except for the document's own.
void scene_scope_look(SCENE_DOCUMENT* document, SCENE_SCOPE* scope);

typedef struct SCENE_PLACE {
    b8 is_in_file;          // The way up from the entity goes to the document's own scope.
    SCENE_SCOPE* top;       // The outermost scope in the document that it is in. 0: it is in the document itself.
    SCENE_SCOPE* instance;  // The outermost one that a file can refer to. 0: none.
} SCENE_PLACE;

SCENE_PLACE scene_place_find(SCENE_DOCUMENT* document, const SCENE_ENTITY_COMP* scene_entity);

// ---- Spawning ----

// Calls the function for each ENTITY_HANDLE in a struct.
// scene_file.c, for scene_copy.c: the entities and everything below them as a scene, whose first entity is an empty one above
// them. `root`: of the scene they are in. The scene stays as it is. 0 without memory. Free it with yfree.
char* scene_entities_write(SCENE_TREE* tree, ENTITY_HANDLE root, const ENTITY_HANDLE* entities, u32 count, u64* out_length);

void scene_handles_visit(const YSTRUCT_DESC* desc, void* structure, void (*function)(ENTITY_HANDLE* handle, void* context), void* context);
// The same for one property, whose value can be anywhere.
void scene_handles_visit_value(const YPROPERTY_DESC* property, void* value, void (*function)(ENTITY_HANDLE* handle, void* context), void* context);
b8 scene_has_handles(const YSTRUCT_DESC* desc);
// Replaces the index of each ENTITY_HANDLE in a struct by an entity.
void scene_handles_resolve(const YSTRUCT_DESC* desc, void* structure, const ENTITY_HANDLE* entities);
/**
 * @brief Spawns entities of a PROTO.
 * @param entities One for each. Those that are valid are there already. The others are made, below their parents.
 * @param scopes The same for its scopes. Afterwards the caller has a reference to each that was made here.
 * @returns False without memory. Then nothing was added, and both lists are as before.
 */
b8 scene_proto_spawn(SCENE_TREE* tree, const PROTO* proto, ENTITY_HANDLE parent, ENTITY_HANDLE* entities, SCENE_SCOPE** scopes);

// A new copy of a file. ENTITY_HANDLE_INVALID with an error in the log.
ENTITY_HANDLE scene_source_spawn(SCENE_TREE* tree, SCENE_SOURCE* source, ENTITY_HANDLE parent);
// The same for a document, which others can't refer to. Destroys it.
ENTITY_HANDLE scene_text_spawn(SCENE_TREE* tree, YTEXT* text, const char* source_name, ENTITY_HANDLE parent);

// ---- Kept texts ----

// A document as a text in the world's memory.
b8 scene_text_keep(SCENE_TREE* tree, const YTEXT* text, char** out_text, u32* out_size);
void scene_kept_free(SCENE_TREE* tree, SCENE_ENTITY_COMP* entity);
// Whether files have this component type.
b8 scene_component_is_in_files(const SCENE_TREE* tree, COMPONENT_ID component, const COMPONENT_DESC* desc);

// ---- Undo (scene_undo.c) ----
// Before each change that isn't one of the program's: what saving does to a scene. It goes with the last change that can be
// undone, so that a scene that goes back to what it was is also saved as it was. False without memory.

b8 scene_undo_note_entity(SCENE_TREE* tree, ENTITY_HANDLE entity);  // Its scope, ID and kept_serial.
b8 scene_undo_note_scope(SCENE_TREE* tree, SCENE_SCOPE* scope);     // Where it is.
b8 scene_undo_note_text(SCENE_TREE* tree, SCENE_SCOPE* scope, const char* text, u32 text_size);
// In a group, before `kept` changes.
b8 scene_undo_kept_push(struct SCENE_UNDO* undo, ENTITY_HANDLE entity);

// For scene_tree.c.
b8 scene_sources_create(SCENE_TREE* tree);
void scene_sources_destroy(SCENE_TREE* tree);  // Before the world.
