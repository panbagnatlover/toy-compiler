/* Loop discovery.
 * If a block heads a loop, the loop must be the
 * innermost loop containing the block.
 * DFS does NOT guarantee parent-child ordering.
 * [Example]
 * 
 * Option 1: naive.
 * Use dominator tree to identify loop heads, then
 * for each loop head, use BFS to find all block
 * members. O(n^2). Have a separate pass to build parent-
 * child relationship and find innermost_loop,
 * namely, sort loop by member size, for each loop,
 * check if it's the parent of some other loops,
 * then, for each block in loop, if innermost_loop is not
 * tagged, tag it with the current loop.
 * O(k log k) + O(k^2) + O(n^2).
 * 
 * 
 * An optimized solution:
 * Inspired by LLVM, which uses the algorithm from
 * A New Algorithm for Identifying Loops in
 * Decompilation (Wei et al., 2007).
 * This solution does not use a dominator tree.
 * Pass 1: run DFS in reverse postorder to tag
 * innermost_loop_header[b] for all blocks. The
 * innermost_loop_header[b] when b is a loop header
 * is tagged to the parent loop header.
 * Pass 2: Tag parent-child relationships and
 * update innermost_loop_header[b] for each header
 * as itself.
 * Pass 3: build loop block membership. For each block,
 * add it to all loops that contain it.
 * 
 * Need proof: tag_header is correct. No other scenarios
 * of graph state at each iteration of DFS.
 */
#include "stdbool.h"
#include "loop.h"

/* Assign each block to the header of the innermost loop
 * that contains the block. */
Block *tag_header_dfs(
    Block *block,
    int depth,
    bool *visited_arr,
    size_t *path_ind_arr,
    LoopContext *c
) {
    visited_arr[block->ind] = true;
    path_ind_arr[block->ind] = depth;

    Block *children[] = { block->bl0, block->bl1 };

    for (uint8_t i = 0; i < 2; i++) {
        Block *child = children[i];
        if (!child) continue;

        /* If child is not visited, visit the child,
         * and update innermost loop header based
         * on the innermost loop header of the child. */
        if (!visited_arr[child->ind]) {
            Block *header = tag_header_dfs(
                child,
                depth + 1,
                visited_arr,
                path_ind_arr,
                c
            );
            tag_header(block, header, c);
        }
        /* If child is visited on the DFS path,
         * mark the child as a loop header. */
        else if (path_ind_arr[child->ind]) {
            Loop **loop_arr = (Loop **) c->block_to_loop.arr;
            if (!loop_arr[child->ind]) {
                Loop new_loop;
                loop_arr[child->ind] = create_loop(&new_loop, child, &c->loops);  // loop->header = child
            }
            tag_header(block, child, c);
        }
        /* If child is not on the DFS path but has
         * no loop header, skip. */
        else if (!c->innermost_loop_header[child->ind]) { /* Skip */ }
        else {
            Block *header = c->innermost_loop_header[child->ind];
            if (path_ind_arr[header->ind]) tag_header(block, header);
            else {
                /* Loop is irreducible. Raise error. */
                raise error();
            }
        }
    }

    path_ind_arr[block->ind] = 0;
    return c->innermost_loop_header[block->ind];
}

/* Tag header on the fly. Intuition:
 * 1. On any DFS path, if A, B are both loop headers
 * and A is deeper than B, and we know one loop
 * must be nested in the other, loop A must be nested
 * in loop B.
 * 2. If block A belongs to both loop 1 and loop 2,
 * either loop 1 is nested in loop 2 or loop 2 is nested
 * in loop 1.
 * 3. If block A belongs to both loop 1 and loop 2,
 * headed by B and C, B and C must be on the DFS path
 * of A.
 * Based on these properties, whenever we identify that
 * a block belongs to multiple loops, we can update
 * the parent-child relationship of these loops. To
 * record the parent-child relationship, we tag
 * innermost_loop_header[loop header] to be the header
 * of the parent loop. This is different from
 * innermost_loop_header[non loop header], which is tagged
 * the header of the current loop. */
void tag_header(Block *a, Block *b, LoopContext *c) {
    if (a == b || !b) return;

    while (c->innermost_loop_header[a->ind]) {
        Block *curr_header = innermost_loop_header[a->ind];

        /* Skip if the current block is a loop header or
         * does not belong to any loop. If the current
         * block is a loop header, its innermost_loop_header
         * must have already been tagged. */
        if (curr_header == b) return;

        /* If a's current loop header (curr_header)
         * is shallower than the candidate loop header (b)
         * on the dfs path, set curr_header to b instead,
         * and set curr_header as a candidate loop header
         * to b. */
        if (path_ind[curr_header->ind] < path_ind[b->ind]) {
            innermost_loop_header[a->ind] = b;
            a = b;
            b = curr_header;
        }
        else a = curr_header;
    }

    c->innermost_loop_header[a->ind] = b;
}

LoopContext *loop_indexing(Array *blocks) {
    /* Initialize LoopContext. */
    LoopContext *c = malloc(sizeof(LoopContext));
    // TODO

    /* Initialize temporary arrays for DFS. */
    Array path_ind;  // 0 means not on current path, fixed blocks->size
    Array visited;  // bool elem, fixed blocks->size

    Block *entry = ((Block **) blocks->arr)[0];
    tag_header_dfs(entry, 1, &visited, &path_ind, c);

    /* Tag parent-child relationships among loops, and update
     * the header of each loop header to itself. */
    for (int i = 0; i < c->loops.total_occupied; i++) {
        Block *header = c->loops[i].header;
        Loop *l = &c->loops[i];

        Block *header_parent = c->innermost_loop_header[header->ind];
        l->parent = c->block_to_loop[header_parent->ind];
        if (l->parent) l->parent->children.add(l);

        c->innermost_loop_header[header->ind] = header;
    }

    /* Tag loop membership. */
    for (int i = 0; i < blocks->size; i++) {
        Block *block = blocks[i];
        Block *header = c->innermost_loop_header[i];
        if (!header) continue;

        Loop *curr = c->block_to_loop[header->ind];
        while (curr) {
            curr->blocks.add(block);
            curr = curr->parent;
        }
    }

    /* Identify exits. If a loop block branches to a block
    * outside the current block set, then the block is an exit. */
    for (int i = 0; i < blocks->size; i++) {
        Block *block = blocks[i];
        Loop *loop = c->block_to_loop[block->ind];
        while (
            loop
            && (
                block->bl0 not in loop->blocks
                || block->bl1 not in loop->blocks
            )
        ) {
            loop->exits.add(block);
            loop = loop->parent;
        }
    }

    return c;
}

/* Insert sentinel blocks at critical loop edges.
 * this is to support live interval splitting during
 * reg allocation. */
void insert_critical_edge_blocks(LoopContext *c, Arena *block_arena) {
    for (loop in c->loops) {
        Loop *loop = loop;
        Block *header = loop->header;
        for (p in header->predecessors) {
            /* Only consider predecessors outside the loop. */
            if (c->block_to_loop[p->ind] == loop) continue;

            /* If the predecessor of a loop header
             * has multiple successors, create a sentinel
             * block between the predecessor and the
             * loop header. */
            if (p->bl1) {
                Block *b = create new block on arena;
                b->type = CRITICAL_LOOP_BLOCK;

                if (p->bl1 == header) p->bl1 = b;
                else p->bl0 = b;
                push_array(p, &b->predecessors);
                update p branch insts if applicable;

                b->bl0 = header;
                for (block in header->predecessors) {
                    if (block == p) replace p with b;
                }

                /* Assign newly created block to the loop
                 * of the predecessor. */
                block_to_loop[b->ind] = block_to_loop[p->ind];
            }
        }
        for (e in loop exits) {
            Block *b = create new block on arena;
            b->type = CRITICAL_LOOP_BLOCK;

            /* Only consider exits outside the loop. */
            Block *s;
            if (e->bl0 not in loop->blocks) {
                s = e->bl0;
                e->bl0 = b;
            }
            else {
                s = e->bl1;
                e->bl1 = b;
            }
            push_array(b, &s->predecessors);
            update e branch insts if applicable;

            b->bl0 = s;
            for (block in s->predecessors) {
                if (block == e) replace e with b;
            }

            /* Assign newly created block to the loop
             * of the successor. */
            block_to_loop[b->ind] = block_to_loop[s->ind];
        }
    }
}
