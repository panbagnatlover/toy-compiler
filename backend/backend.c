/* End-to-end backend.
 * TODO: naming conventions of procedures. */

#include "context.h"
#include "cfg.h"
#include "loop.h"
#include "aliasmap.h"
#include "optimization.h"
#include "scheduling.h"
#include "profiling.h"
#include "allocation.h"

/* Input is a list of instructions. */
int backend(Context *c) {
    ErrCode e = NO_ERR;

    /* Build CFG. */
    Block *entry = buildCFG(c->inst_arena); // TODO: inst in arena or array?

    /* Initial simplification. */
    simplifyCFG(entry);
    Array *blocks = orderCFG(entry);

    /* SSA lifting. */
    SSALifting(blocks);

    /* Alias analysis. */
    AliasState *alias_state = alias_analysis(blocks);

    /* Mem2reg: constant propagation & reg promotion. */
    e = mem2reg(blocks, alias_state);
    if (e) goto cleanup;

    /* DCE */
    LivenessContext *l = liveness_mem(blocks);
    dce(blocks, l);
    free_liveness_context(l);

    /* Run simplification after analysis. */
    simplifyCFG(entry);
    blocks = orderCFG(entry);

    /* Mark each var stack variable or reg. */
    tag_var_type(blocks);

    /* Instruction selection. */
    blocks = selection(blocks, c);  // TODO: dominator and memory chain
    simplifyCFG(entry);
    blocks = orderCFG(entry);

    /* Loop indexing. */
    LoopContext *loop_c = loop_indexing(entry);
    insert_critical_edge_blocks(loop_c, c->block_arena);
    blocks = orderCFG(entry);

    /* Profiling. */
    Array *loop_weights = loop_profiling(loop_c);
    Array *block_weights = block_profiling(blocks, loop_c, loop_weights);

    /* Pre-alloc scheduling. */
    LivenessContext *live_c = liveness_vreg(blocks);
    LivenessDFAObject *objs = (LivenessDFAObject *) live_c->objs->arr;
    scheduling(blocks, true, objs);

    /* Register allocation. */
    void allocation(blocks, block_weights, loop_c, objs);

    /* Peephole optimization. */
    // TODO

    /* Run simplification after peephole. */
    simplifyCFG(entry);
    blocks = orderCFG(entry);

    /* TODO: replace stack variables with offset locations.
     * Keep a var -> offset dict, for every instruction,
     * scan stack allocated vars, for each var, if no loc,
     * assign to curr_offset, assign dict, increment
     * curr_offset. Taken into account alignment and large
     * offsets. This needs to happen before scheduling.
     * TODO: ADR a, b -> change to ADD a, SP, #offset if b is offset.
     * TODO: act as a legalizer. Take into account
     * constant size limits. */

    /* 2nd round scheduling. */
    scheduling(blocks, false, NULL);

    /* Flatten CFG. Emit final instructions. */
    flattenCFG(entry);

    return 0;

cleanup:
    return 1;
}

/* 
Assume mem2reg is run, so no *ERR, etc.
TODO: when getting mem object, set linkage with operand and variable.
for array, x = a[i] -> a[i] serve as a unity.

Step 1: use alias state obj pool size as domain.
Step 2: loop through each block, each instruction,
initialize and index bit arrays.
If all_mem MAY be used, mark all mem live (ones array).
If (a, ALL_VAL) MAY be used, mark all mem with a base live.

Note that *p = a: p cannot point to a vreg,
because if so, vreg's addr must have been taken at some point,
but that makes vreg a stack variable.
*/
