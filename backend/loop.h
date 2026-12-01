#ifndef H_LOOP
#define H_LOOP

#include "array.h"
#include "arena.h"
#include "block.h"

typedef struct {
    Block *header;
    Array blocks;  // TODO: sorted or plain array?
    Array exits;  // Array of Block *
    Loop *parent;
    Loop *children;
} Loop;

typedef struct {
    Arena loops;

    /* Mapping from block->ind to innermost loop. */
    Array block_to_loop;

    /* Mapping from block->ind to the innermost loop header. */
    Array innermost_loop_header;
} LoopContext;

/* Returns location in arena. */
Loop *create_loop(Loop *loop, Block *header, Arena *loops) {
    loop->header = header;
    copy loop to arena;
}

LoopContext *loop_indexing(Array *blocks);
void insert_critical_edge_blocks(LoopContext *c, Arena *block_arena);

#endif
