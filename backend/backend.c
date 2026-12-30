/* End-to-end backend.
 * TODO: naming conventions of procedures. */

#include "context.h"
#include "cfg.h"
#include "loop.h"
#include "dominator.h"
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

    /* Create dominator tree. */
    init_dominator(blocks, c);

    /* Mark each var stack variable or reg. */
    tag_var_type(blocks);

    /* Instruction selection. */
    blocks = selection(blocks, c);  // TODO: memory chain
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
    RegAllocContext *alloc_c = allocation(blocks, block_weights, loop_c, objs);

    /* Run simplification after allocation. */
    simplifyCFG(entry);
    blocks = orderCFG(entry);

    /* Peephole optimization. */
    post_alloc_peephole(blocks, live_c);

    /* Lower stack-allocated variables to
     * stack locations and legalize constants
     * in instructions. */
    size_t offset = var2stack(blocks, c);
    epilogue(b_exit, offset, alloc_c);
    prologue(b_entry, offset, alloc_c);

    /* 2nd round scheduling. */
    scheduling(blocks, false, NULL);

    /* Flatten CFG. Emit final instructions. */
    flattenCFG(entry);

    return 0;

cleanup:
    return 1;
}

/* 
 TODO for tmr:
 1. follow up - SArray insertion and removal O(n)
 2. Prologue and epilogue
*/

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
