#pragma once
/* Per-module YHEAP / ymemory allocator routing for WAMR. */

#include "defines.h"
#include "memory/yheap.h"

typedef struct YWAMR_ALLOC_SCOPE {
    YHEAP* heap;
    b8* oom_flag;
    struct YWAMR_ALLOC_SCOPE* prev;
} YWAMR_ALLOC_SCOPE;

void ywamr_alloc_scope_push(YWAMR_ALLOC_SCOPE* scope, YHEAP* heap, b8* oom_flag);
void ywamr_alloc_scope_pop(YWAMR_ALLOC_SCOPE* scope);

void* ywamr_malloc(unsigned size);
void* ywamr_realloc(void* ptr, unsigned size);
void ywamr_free(void* ptr);
