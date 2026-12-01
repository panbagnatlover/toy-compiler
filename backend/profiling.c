/* Loop and block profiling. */
#include "profiling.h"

#define BASE_LOOP_EXECUTION_COUNT 10

Array *loop_profiling(LoopContext *lc) {
    Array depths;
    Array *weights;

    /* Tag loop depth. */
    for (loop in loops) {
        if (loop->parent) continue;

        Array queue;
        push loop to queue;
        uint8_t depth = 1;
        size_t front = 0;
        while (queue.size) {
            uint8_t size = queue.size;
            while (size) {
                Loop *loop = queue[front++];
                depths[loop->ind] = depth;
                for (child in loop->children) push child to queue;
                size--;
            }
        }
    }

    for (loop in loops) {
        size_t weight = pow(BASE_LOOP_EXECUTION_COUNT, depths[loop->ind]);
        weights[loop->ind] = weight;
    }
    return weights;
}

Array *block_profiling(Array *blocks, LoopContext *lc, Array *loop_weights) {
    Array scale;  // Initialize all to 1
    Array *weights;

    /* In reverse postorder, so parent is always processed
     * before children. */
    for (block in blocks) {
        if (block->bl1 && block has backedge) {
            scale[backedge] *= 0.9;
            scale[non backedge] *= 0.1;
        }
        else if (block->bl1) {
            scale[block->bl0->ind] *= 0.5;
            scale[block->bl0->ind] *= 0.5;
        }
    }

    for (block in blocks) {
        Loop *loop = lc->block_to_loop[block->ind];
        size_t weight = loop ? loop_weights[loop->ind] : 1;
        block_weights[block->ind] = scale[block->ind] * weight;
    }

    return weights;
}
