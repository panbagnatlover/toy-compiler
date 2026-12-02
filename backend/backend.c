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
    allocation(blocks, block_weights, loop_c, objs);

    /* Run simplification after allocation. */
    simplifyCFG(entry);
    blocks = orderCFG(entry);

    /* Peephole optimization. */
    post_alloc_peephole(blocks, live_c);

    /* Lower stack-allocated variables to
     * stack locations and legalize constants
     * in instructions. */
    var2stack(blocks, c);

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
 1. aliasmap bug.
 *x = y -> if pt(x) MAY= pt(a, ALL_VAL) for any base a,
 for all q in pt(a, i) for all i including ALL_VAL,
 pt(q) MAY= pt(y) and val(q) MAY= val(y).
 If pt(x) MAY= ALL_MEM, for all mem in the pool,
 pt(mem) MAY= pt(y) and val(mem) MAY= val(y).
 When creating new variables, set change flag to true.
 Distinguish between MAY_ALL_MEM and MAY_ALL_ERR.
 2. Prologue and epilogue
 3. Selection alias proofs
 4. var only stack if b in a = &b
 5. Dominator tree, mem chain
 6. loop->blocks sorted or not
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
