#ifndef H_ALLOCATION
#define H_ALLOCATION

#include "arena.h"
#include "array.h"
#include "inst.h"
#include "liveness.h"

#define NUM_REG 30
#define MIN_SPLIT_INTERVAL_SIZE 3
#define MIN_SPLIT_INTER_BLOCK_SPARCITY_THRES 2

typedef struct {
    Arena var_info;
    /* Var * -> VarInfo *.
     * Use a dict because var arena can expand in size
     * as new variables are created from splitting and
     * spilling. */
    Dict var_to_info;  // Var * to VarInfo *.

    Arena slots;
    /* Inst * -> Slot *.
     * Use a dict because inst arena can expand in size
     * as new instructions are created from splitting
     * and spilling. */
    Dict inst_to_slot;

    /* Block ind -> DLL.
     * Use an array because block arena doesn't grow in size. */
    Array block_to_slots;

    /* Loop ind -> SArray of intervals. */
    Array loop_intervals;

    /* Reg -> SArray of intervals.
     * A flat array with size NUM_REG * block arena size.
     * Each element is a sorted array of intervals.
     * Allows O(1) lookup of intervals. */
    Array reg_intervals;

    uint8_t used_callee_saved_reg[NUM_REG];
} RegAllocContext;

RegAllocContext *allocation(Array *blocks, Array *block_weights, LoopContext *lc, LivenessDFAObject *objs);
void post_alloc_peephole(Array *blocks, RegAllocContext *c);

#endif
