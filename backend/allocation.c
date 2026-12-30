/*
 * Decision: do coalescing as a greedy pre-pass.
 * Based on the paper, greedy heuristics in a separate
 * pass does not generate materially different
 * results from the optimal integrated solution.
 * Need to implement splitting to account for the
 * drawback of register pressure as a result of coalescing.
 * 
 * Decision: MOV insertion and spilling rewrite on the fly.
 * 
 * Decision: no need to maintain reg pressure at every slot.
 * Reg pressure estimated by eviction cost of interfering
 * ranges.
 * 
 * Decision: Slot object to specify slot locations.
 * 
 * Decision: interval by block boundaries instead of
 * across blocks. Control flow is easier to reason about
 * and MOV insertion accompanies by block insertion
 * is easier to implement. This is different from LLVM.
 * 
 * TODO: separate out slot and interval implementation?
 * TODO: change block_info->loop to lc->block_to_loop[block->ind]
 * TODO: follow up. Right now a block's execution weight
 * is estimated by its loop execution weight. But a block
 * can have its own execution weight too.
 */

#include "sarray.h"
#include "pqueue.h"
#include "block.h"
#include "loop.h"
#include "allocation.h"

typedef struct {
    DLLElem *prev;
    DLLElem *next;
    size_t ind;  // Represents local order in a block.
    Inst *inst;  // The instruction right after the slot.
} Slot;

typedef struct {
    Slot *start;
    Slot *end;
    Block *block;
    Var *var;
    Array uses;  // fixed at 6
    Array defs;  // fixed at 6
} LiveInterval;

typedef struct {
    int est_profit;
    SArray *split_intervals;
    SArray *orig_intervals_after_split;
} SplitProfit;

typedef struct {
    enum { NO_SPLIT, HOT_LOOP, INTER_BLOCK, INTRA_BLOCK } type;
    SplitProfit sp;
    void *interval_obj;
} SplitStrategy;

typedef struct {
    Var *var;
    SArray intervals;  // Live intervals for a var
    Reg assigned_reg;  // 0 = spill
    int spill_weight;  // SIZE_MAX = unset
} VarInfo;

void insert_live_interval(SArray *array, LiveInterval *interval) {

}

void remove_live_interval(SArray *array, LiveInterval *interval) {

}

bool eq_live_interval(LiveInterval *i1, LiveInterval *i2) {
    if (i1->var != i2->var) return false;
    if (i1->start != i2->start) return false;
    if (i1->end != i2->end) return false;
    if (i1->block != i2->block) return false;
    return true;
}

/* Returns true if l1 intervals completely cover l2 intervals.
 * Var does not matter. */
bool cover_live_interval_set(SArray *l1, SArray *l2) {

}

/* Remove intervals that exist in both l1 and l2 from l1. */
void diff_live_interval_set(SArray *l1, SArray *l2) {

}

/* Merge l2 into l1. l2 cannot interfere with l1. */
void merge_live_interval_set(SArray *l1, SArray *l2) {

}

/* Split v2 from v1. Update v1 in place. Var does not matter. */
void split_live_interval_set(SArray *l1, SArray *l2) {

}

// /* Returns true if two live intervals interfere. */
// bool has_interference_ii(LiveInterval *i1, LiveInterval *i2) {
//     if (!i1 || !i2) return false;
//     if (i1->block != i2->block) return false;
//     return i1->end->ind >= i2->start->ind && i1->start->ind <= i2->end->ind;
// }

/* Returns true if two live interval sets interfere. */
bool has_interference(SArray *r1, SArray *r2) {
    // TODO
}

/* Given two live interval sets l1 and l2, return all
 * intervals in l2 that interferes with l1. */
SArray *query_interference(SArray *l1, SArray *l2) {
    // TODO
}

int priority_func(VarInfo *info) {
    /* TODO: Take into account spill cost, loop
     * depth, number of uses / defs, range size, etc. */
}

/* Given live intervals, find a free reg that can fit
 * the live intervals. */
// TODO - consider better search method than linear?
Reg find_free_reg(SArray *intervals, Array *reg_intervals) {
    for (uint8_t r = 0; r < NUM_REG; r++) {
        if (has_interference(intervals, reg_intervals[r]))
            continue;
        return (Reg) r;
    }
    return SPILLED;
}

LiveInterval *find_live_interval_at_slot(SArray *intervals, Slot *slot) {

}

/* Given a program point and a vreg, return true if vreg
 * is live at the program point. */
bool is_live(Var *var, Slot *slot) {
    // TODO
}

/* Insert MOV instruction at the input slot
 * and return the newly created slot.
 * Reindex slots as needed. E.g., given
 * original slot sequence as follows:
 * slot 1 - inst A
 * slot 2 - inst B
 * slot 3 - inst C
 * slot 4
 * 
 * Result of inserting MOV at slot 3:
 * slot 1 - inst A
 * slot 2 - inst B
 * slot n - MOV x1, x
 * slot 3 - inst C
 * slot 4
 * x's live range is reset to [..., n].
 * x1's live range is set to [3, ...].
 * For other variables, live interval does not change.
 * Slots n, 3, 4 are reindexed. */
Slot *mov_insertion(Slot *slot, Var *lhs, Var *rhs) {
    /* Validate that the insertion point is not the live-in
     * slot. */
    if (!slot->prev) raise error;

    /* Validate that the variable for interval splitting
     * is live at the split slot. */
    if (!is_live(rhs, slot)) raise error;

    /* Create MOV instruction and slot object. */
    Inst *n_inst = create a new MOV instruction;
    n_inst->rhs = rhs;
    n_inst->lhs = lhs;

    Slot *n_slot = create a new Slot;
    n_slot->inst = n_inst;
    inst_to_slot[inst] = n_slot;

    insert_dll_elem(n_inst, slot->inst, &slot->inst->block->insts);
    insert_dll_elem(n_slot, slot, &c->block_to_slots[slot->inst->block->ind]);

    /* Renumber subsequent slots. */
    n_slot->ind = ((Slot *) n_slot->prev)->ind++;
    Slot *curr = n_slot->next;
    Slot *prev = n_slot;
    while (curr && curr->ind == prev->ind) {
        curr->ind++;
        prev = curr;
        curr = curr->next;
    }
    return n_slot;
}

RegAllocContext *allocation(Array *blocks, Array *block_weights, LoopContext *lc, LivenessDFAObject *objs) {
    // TODO: precolor
    if (NUM_REG - precolored_regs < MAX_OPERAND) raise error;

    RegAllocContext *c = init_reg_alloc_context();

    /* Create live intervals, slots, and loop intervals. */
    init_alloc(blocks, lc, objs, c);

    /* Coalescing pre-pass. */
    coalescing(blocks, c);

    /* Push each var_info to priority queue. */
    PQueue worklist;
    for (var_info in var_to_info) {
        if (var_info is not null) insert_pq(&var_info, &worklist);
    }

    while (worklist.size) {
        VarInfo *info = (VarInfo *) top_pq(&worklist);

        /* Try assigning intervals to a free register. */
        Reg reg = find_free_reg(info->intervals, c->reg_intervals);
        if (reg != SPILLED) {
            info->assigned_reg = reg;
            continue;
        }

        /* Find the first register where the eviction
         * cost of assigned intervals that conflict
         * with the incoming intervals is lower than the
         * spill weight of the incoming intervals, evict the
         * conflicting ranges, and assign the incoming
         * range. Note that intervals created from spilling
         * always takes priority because its lifetime is
         * one slot and spill weight is SIZE_MAX. */
        else {
            bool assigned = false;
            for (int r = 0; r < NUM_REG; r++) {
                Array *intervals = query_interference(info->intervals, reg_intervals[r]->intervals);
                int eviction_cost = 0;

                Array *var_info_arr;
                for (interval in intervals) {
                    if (interval->var already in var_info_arr) continue;
                    VarInfo *var_info = var_to_info[interval->var];
                    size_t spill_weight = calc_spill_weight(var_info);
                    if (spill_weight == SIZE_MAX) {
                        eviction_cost = SIZE_MAX;
                        break;
                    }
                    eviction_cost += calc_spill_weight(var_info);
                    add var_info to var_info_arr;
                }

                if (eviction_cost < calc_spill_weight(info)) {
                    for (var_info in var_info_arr) {
                        diff_live_interval_set(reg_intervals[r], var_info->intervals);
                        push_pq(&var_info, &worklist);
                    }
                    info->assigned_reg = (Reg) r;
                    merge_live_interval_set(reg_intervals[r], var_info->intervals);
                    assigned = true;
                    break;
                }
            }
            if (assigned) continue;
        }

        /* Try splitting the incoming intervals
         * for better assignment opportunities, and
         * add the new intervals to queue. Note that
         * this cannot result in infinite recursion
         * since split intervals can only be smaller,
         * and at some point, intervals cannot be split
         * further. */
        SplitStrategy p1, p2, p3;
        SplitStrategy winner;

        p1 = try_hot_loop_splitting(info, c);
        p2 = try_inter_block_splitting(info, c);
        p3 = try_intra_block_splitting(info, c);
        winner = p1.profit > p2.profit ? p1 : p2;
        winner = winner.profit > p3.profit ? winner : p3;

        if (winner.profit) {
            switch (winner.type) {
                case HOT_LOOP:
                    split_around_loop(info, winner, &worklist);
                    break;
                case INTER_BLOCK:
                    ranges = split_around_block(info, winner, &worklist);
                    spill background range;
                    push foreground ranges to queue;
                    break;
                case INTRA_BLOCK:
                    ranges = split_within_block(info, winner, &worklist);
                    spill foreground ranges;
                    push background range to queue;
                    break;
                default:
            }
            continue;
        }
    
        /* Spill the live range if no other allocation
        * methods apply. */
        spilling(info, &worklist);
    }

    for (interval_set in reg_intervals) {
        for (interval in interval_set) {
            for (each use in interval->uses) {
                replace vreg in use with info->assigned_reg;
            }
            for (each def in interval->defs) {
                replace vreg in def with info->assigned_reg;
            }
        }
    }

cleanup:
    // TODO - free everything but keep slots
}

RegAllocContext *init_reg_alloc_context(void) {
    RegAllocContext *c = malloc(sizeof(RegAllocContext));
    // TODO
    return c;
}

/* Create var info, slots, and loop intervals. Populate live intervals
 * for each vreg variable. */
void init_alloc(Array *blocks, LoopContext *lc, LivenessDFAObject *objs, RegAllocContext *c) {
    /* Build live intervals from liveness state. */
    Dict *var_to_info;
    Array *loop_to_info;

    for (each block in blocks) {
        DLL slots = &c->block_to_slots[block->ind];

        /* Initialize slot counter. Leave index gaps between 
         * slots to make reindexing after insertion efficient. */
        size_t slot_index = (block->insts.size + 1) * 4;

        /* Initialize slot for live-out's. */
        initialize slot based on live out, insert to slots;
        slot->ind = slot->index;
        slot_index -= 4;

        for each live out var {
            check if var_info already exists, if not, create new;
            create new interval with start = slot, end = slot;
            vreg curr_interval = interval;
        }

        /* Create slots and intervals from liveness states. */
        for each instruction {
            create new slot, insert front to block_to_slots[block->ind];
            slot->ind = slot_index;
            slot_index -= 4;

            update liveness state;

            for each live var from liveness state {
                check if var_info already exists, if not, create new;
                /* If the variable is live before and after the instruction,
                 * extend its current interval. */
                if (vreg curr interval starts with slot->next) {
                    extend start curr_interval to slot;
                    if (vreg is used in inst) add inst to curr_interval.uses;
                }
                /* If the variable is live before and dead after the instruction,
                 * create a new interval. Note that the variable must
                 * be used by the current instruction in this case. */
                else if (vreg has no curr interval) {
                    create a new interval;
                    interval->start = slot;
                    interval->end = slot;
                    add inst to interval->uses;
                    vreg curr interval = interval;
                }
            }

            // TODO: how to add defs to intervals?
            if (inst->lhs vreg var exists) {
                /* If the variable is dead before and live after
                 * the instruction, it must be the LHS of the
                 * instruction. Reset its current interval. */
                if (var has curr interval) {
                    add inst to curr interval->defs;
                    push vreg curr interval to var info intervals;
                    vreg curr interval = NULL;
                }
                /* If the variable is dead before and after
                 * the instruction, and it has not been cleared
                 * by a prior DCE round, it likely has side
                 * effects. Precolor the lhs of the instruction. */
                else {
                    replace lhs var with NULL;
                    lhs vreg -> reg = REG_X0;
                }
            }
        }

        initialize slot based on live in, insert to slots;
        slot->ind = 0;

        /* Live in var must have already existed in the next slot. */
        for each live in var {
            if (!var curr interval) raise error;
            extend start in curr_interval to slot;
            push curr_interval to intervals;
        }

        /* Add block interval to loop intervals. */
        Loop *loop = lc->block_to_loop[block->ind];
        create interval from live in and live out slots;
        while (loop) {
            add interval to loop_intervals[loop->ind];
            loop = loop->parent;
        }
    }
}

/* Scan all copy instructions and merge non-overlapping
 * intervals. */
// TODO: in inst selection, remove MOV r, r.
void coalescing(Array *blocks, RegAllocContext *c) {
    for (block in blocks) {
        for (each inst) {
            if (inst is MOV r1, r2) {
                Var *lhs = inst->lhs.var;
                Var *rhs = inst->rhs.var;
                VarInfo *l_info = c->var_to_info[lhs->ind];
                VarInfo *r_info = c->var_to_info[rhs->ind];

                if (
                    has_interference_ss(l_info->intervals, r_info->intervals)
                ) continue;

                /* Rewrite rhs var into lhs var in all instructions. */
                for (interval in r_info->intervals) {
                    for (use in interval->uses) {
                        replace used rhs var with lhs var;
                    }
                    for (def in interval->defs) {
                        replace def rhs var with lhs var;
                    }
                }

                /* Merge the rhs variable into the lhs variable. */
                merge_live_interval_set(l_info->intervals, r_info->intervals);
                remove rhs from var_to_var_info;
            }

            /* Get rid of MOV r, r instructions. Mov r, r can be a
             * consequence of prior rounds of coalescing. */
            if (inst is MOV r, r) {
                /* Identify intervals before and after the MOV instruction. */
                Slot *before_mov = inst_to_slot[inst];
                Slot *after_mov = before_mov->next;
                LiveInterval *a = find_live_interval_at_slot(l_info->intervals, before_mov);
                LiveInterval *b = find_live_interval_at_slot(l_info->intervals, after_mov);

                /* Remove the instruction and its slot. */
                remove inst from a->uses;
                remove inst from b->defs;
                remove_ddl_elem(before_mov, &block_to_slots[block->ind]);
                remove_ddl_elem(inst, &block->insts);

                /* If the instruction resulted in separate intervals,
                 * merge the intervals. */
                if (a != b) merge_live_interval(a, b);
            }
        }
    }
}

/* Post-allocation peephole round to clean up several
 * patterns:
 * 1. STR r0, [x]; LDR r1, [x] -> MOV r1, r0.
 * Where x is a spilled vreg, r0 is not
 * rewritten between the instructions, and
 * x is not rewritten between the instructions.
 * Note that nothing else can alias with [x]
 * because x is a vreg lowered to the stack
 * by the compiler.
 * 2. LDR r0, [x]; LDR r1, [x] -> MOV r1, r0.
 * Where x is a spilled vreg, x is not rewritten
 * between the instructions, and r0 is not
 * rewritten between the instructions.
 * 3. STR r0, [x]; STR r1, [x] -> drop first STR.
 * Where x is a spilled vreg, and no LDR from x
 * between the instructions.
 * 4. defines r0; MOV r1, r0 -> defines r1.
 * Where r0 has no use other than the MOV,
 * and r1 is not used or defined between
 * instructions.
 * 5. MOV r1, r0; use r1 -> use r0.
 * Where r0 and r1 are both not rewritten
 * between instructions.
 * 6. MOV r, r -> remove directly.
 * 7. MOV r1, r0; MOV r0, r1 -> drop second MOV.
 * Note that this would be taken care of by 5 and 6.
 * 8. define r; define r. -> drop first def.
 * Where r is not used between instructions. */
void post_alloc_peephole(Array *blocks, RegAllocContext *c) {
    // TODO: still need slots from alloc. Rest tmp structures can be removed by this point
    for (block in blocks) {
        /* Forward pass: handle scenarios 1, 2, 5, 6, 7. */
        last_load;
        last_store;
        last_write;

        for (each inst) {
            if (inst is ldr r, x) {
                str_inst = last_store[x];
                ldr_inst = last_load[x];
                if (
                    str_inst not NULL
                    && ([str_inst->vreg] NULL or before str_inst)
                ) {
                    change inst to mov r, str_inst->vreg;
                }
                else if (
                    ldr_inst not NULL
                    && (last_write[ldr_inst->vreg] NULL or before ldr_inst)
                    && (str_inst NULL or before ldr_inst)
                ) {
                    change inst to mov r, ldr_inst->vreg;
                }
                else {
                    last_load[x] = inst;
                }
            }

            if (inst is str r, x) {
                last_store[x] = inst;
            }

            for any used reg {
                if (last_write[reg] is not MOV) continue;
                rhs = last_write[reg]->rhs;
                if (last_write[rhs] NULL or before last_write[reg])
                    replace used reg with rhs;
            }

            if (inst is MOV r, r) {
                remove MOV;
                continue;
            }

            if (inst has lhs reg) {
                last_write[lhs] = inst;
            }
        }

        /* Backward pass: handle scenarios 3, 4, 8. */
        next_use = dummy live inst;
        next_write;
        next_load = dummy use inst;
        pending_movs;

        for (each inst backwards) {
            if (inst defines reg lhs && reg dead after && inst has no side effect) {
                remove inst;
                continue;
            }

            if (inst is STR r, [x]) {
                if (!next_load[x]) {
                    remove inst;
                    continue;
                }
                next_load[x] = NULL;
            }

            /* Note that, reg cannot have next def inst as MOV,
            * because reg would've already been cleared out.
            * Also, by design, any special effect dead inst
            * would have assigned lhs of X0. */
            if (inst has reg lhs) {
                if (next_use[lhs] is MOV inst && that inst is in pending_movs) {
                    Reg new_lhs = next_use[lhs]->lhs;
                    next_use[lhs] = NULL;
                    rewrite inst->lhs to new_lhs;
                    remove MOV inst from pending_movs;
                    remove MOV inst;
                }

                if (inst is LDR r, [x]) {
                    next_load[x] = inst;
                }

                next_use[inst->lhs] = NULL;
                next_write[inst->lhs] = inst;
            }

            if (inst is MOV r1, r0 && !next_use[r0]) {
                add inst to pending_movs;
            }

            for (used reg) {
                if (next_use[reg] is MOV inst) {
                    remove MOV from pending MOV if exists;
                }
                if (next_write[reg] is MOV inst) {
                    remove MOV from pending MOV if exists;
                }
                next_use[reg] = curr inst;
            }
        }
    }

    // TODO - free slots
}

void spilling(VarInfo *info, PQueue *worklist) {
    mark info->var->var_type == VAR_SPILLED;

    for (interval in info->intervals) {
        for (use in interval->uses) {
            /* Note that, since we remove all MOV r, r instructions
            * during instruction selection and coalescing,
            * x1 != x2 in MOV x1, x2. */
            if (use is MOV x1, x2) {
                rewrite to LDR x1, x2;
            }
            else {
                create a new var and interval for r_tmp, tmp_info;

                /* Insert a new LDR instruction and slot before the use
                * instruction. Note that all live intervals that were
                * live before the use instruction would be live through
                * the new instruction. */
                insert LDR r_tmp, info->var.loc before the use and insert new slot;
                replace info->var with r_tmp in use inst;

                /* Mark the new interval live at only one slot. */
                interval.start = slot before use;
                interval.end = interval.start;

                add LDR inst to tmp_info->defs;
                add use to tmp_info->uses;

                /* Assign infinite spill weight to tmp info,
                * so the interval cannot be spilled. */
                tmp_info->spill_weight = SIZE_MAX;
                /* Add the new interval to worklist. */
                insert_pqueue(tmp_info, worklist);
            }
        }

        for (def in interval->defs) {
            if (def is MOV x1, x2) {
                rewrite to STR x2, x1;
            }
            else {
                create a new var and interval for r_tmp, tmp_info;

                insert STR r_tmp, info->var.loc after the def and insert new slot;
                replace info->var with r_tmp in def inst;

                interval.start = slot before STR;
                interval.end = interval.start;

                add def to tmp_info->defs;
                add STR inst to tmp_info->uses;

                /* Assign infinite spill weight to tmp info,
                * so the interval cannot be spilled. */
                tmp_info->spill_weight = SIZE_MAX;
                /* Add the new interval to worklist. */
                insert_pqueue(tmp_info, worklist);
            }
        }
    }

    free var_info, incl. uses, defs, intervals, etc.;
    remove var from var_to_info dict;
}

int calc_spill_weight(VarInfo *info) {
    // TODO: If cached, just return cache

    /* If spill weight is already set to SIZE_MAX,
     * the variable cannot be spilled. */
    if (info->spill_weight == SIZE_MAX) return SIZE_MAX;

    int total = 0;
    for (each interval) {
        for each use {
            total += execution_weight of use->block;
        }
        for each def {
            total += execution_weight of def->block;
        }
    }
    info->spill_weight = total;
    return total;
}

/* Estimate reg pressure of a VarInfo by
 * taking the avg cost of evicting conflicting intervals
 * from an existing register. */
int calc_reg_pressure(VarInfo *info, RegAllocContext *c) {
    int total_eviction_cost = 0;
    int total_regs;

    for each reg {
        SArray *intervals = query_interference(info->intervals, c->reg_intervals);
        if (intervals not empty) total_regs++;
        for (interval in intervals) {
            VarInfo * v_info = var_to_info[interval->var];
            total_eviction_cost += calc_spill_weight(info);
        }
    }
    if (total_regs < NUM_REG) return 0;
    return total_eviction_cost / total_regs;
}

/* Estimate profit of splitting interval sets from
 * orig->intervals, without considering the cost
 * of MOV insertion, with two strategies at play:
 * estimate the profit of spilling split intervals
 * to relieve reg pressure, or the profit of
 * assigning split intervals to register.
 * Take the greater value of the two. */
SplitProfit calc_gross_profit(VarInfo *orig, SArray *split_intervals, RegAllocContext *c) {
    int baseline = calc_spill_weight(orig);

    VarInfo split_info = {NULL, split_intervals, REG_NA, ...};
    VarInfo new_info = deep copy if orig;
    split_live_interval_set(new_info.intervals, split_intervals);

    int split_spill_weight = calc_spill_weight(&split_info);
    int split_reg_pressure = calc_reg_pressure(&split_info, c);
    int new_spill_weight = calc_spill_weight(&new_info);
    int new_reg_pressure = calc_reg_pressure(&new_info, c);

    int s1 = baseline - (split_spill_weight + new_reg_pressure);
    int s2 = baseline - (new_spill_weight + split_reg_pressure);
    int profit = s1 > s2 ? s1 : s2;

    SplitProfit p = { profit > 0 ? profit : 0, new_info.intervals };
    return p;
}

/* Strategy for hot loop splitting:
 * If a var interval set covers a hot loop completely,
 * try splitting out the hot loop region. If the
 * interval set covers multiple loops, select the loop
 * that yields the greatest profit from splitting. */
SplitStrategy try_hot_loop_splitting(VarInfo *info, RegAllocContext *c) {
    SplitStrategy res;
    res.sp.est_profit = 0;
    res.type = NO_SPLIT;

    for (each interval in info->intervals) {
        Loop *loop = get loop;
        if (loop is already assessed) continue;
        if (
            !cover_live_interval_set(
                info->intervals,
                c->loop_intervals[loop->ind]
            )
        ) {
            add loop to assessed;
            continue;
        }
        SplitProfit sp = calc_gross_profit(info, c->loop_intervals[loop->ind], c);
        if (!sp.est_profit) continue;

        /* Adjust profit by subtracting the execution weights
         * of predecessors where the variable is live out, and
         * successors where the variable is live in. This is because
         * MOV instructions would be inserted after these predecessors
         * and before these successors, costing 1 cycle for each iteration. */
        for (p in loop->header->predecessors) {
            if (block_in_loop(p, loop)) continue;

            get slot at live out of p;
            if (is_live(info->var, slot))
                sp.est_profit -= execution weight of p;
        }

        for (e in loop->exits) {
            Block *s = !block_in_loop(e->bl0, loop) ? e->bl0 : e->bl1;
            get slot at live in of s;
            if (is_live(info->var, slot))
                sp.est_profit -= execution_weight of s;
        }
        if (sp.est_profit > res.profit) {
            res.interval_obj = (void *) loop;
            res.sp = sp;
            res.type = HOT_LOOP;
        }
    }

    return res;
}

/* Strategy for inter block splitting:
 * For all intervals that cover entire blocks,
 * if the block has uses or defs, carve out a
 * new interval starting from the first use / def and end
 * with the last use / def, then spill the background
 * interval. Note that every split interval can be
 * assigned a new variable. */
SplitStrategy try_inter_block_splitting(VarInfo *info, RegAllocContext *c) {
    SplitStrategy res;
    res.sp.est_profit = 0;
    res.type = NO_SPLIT;

    int total_uses = 0;
    int total_defs = 0;
    int total_blocks = 0;
    Block *last_block = NULL;

    for (each interval in info->intervals) {
        if (interval->block != last_block) {
            total_blocks++;
            last_block = interval->block;
        }
        if (interval->uses.size or interval->defs.size) {
            total_uses += interval->uses.size;
            total_defs += interval->defs.size;
        }
    }

    /* Only apply the splitting if the uses and defs
     * across blocks are sparse. */
    int sparcity = total_blocks / (total_uses + total_defs);
    if (sparcity < MIN_SPLIT_INTER_BLOCK_SPARCITY_THRES) return res;

    /* Assess profitability of splits. */
    int cost = 0;
    SArray *split_intervals;

    for (each interval) {
        if (interval size < MIN_SPLIT_INTERVAL_SIZE) continue;
        if (interval does not cover entire block) {
            continue;
        }

        LiveInterval *interval = create new interval, start before first use / def, end before last use / def;
        cost += (1 + is_live(info->var, slot after last use or def) ? 1 : 0) * execution_weight;
        push interval to split_intervals;
    }

    if (!split_intervals->size) goto cleanup;

    SplitProfit sp = calc_gross_profit(info, split_intervals, c);
    sp.est_profit -= cost;

    if (sp.est_profit > 0) {
        res.sp = sp;
        res.type = INTER_BLOCK;
        res.interval_obj = (void *) split_intervals;
    }

cleanup:
    // Free tmp arrays
    return res;
}

/* Strategy for intra block splitting:
 * If local reg pressure is high within a block,
 * carve out an interval for the high pressure
 * region. The interval starts after a use or
 * after a def, and ends before the next use.
 * Note that every split interval can
 * be assigned a new variable. */
SplitStrategy try_intra_block_splitting(VarInfo *info, RegAllocContext *c) {
    SplitStrategy res;
    res.sp.est_profit = 0;
    res.type = NO_SPLIT;

    SArray *split_intervals;
    int cost = 0;

    for (each interval) {
        if (interval size < MIN_SPLIT_INTERVAL_SIZE) continue;

        LiveInterval *curr_interval = NULL;
        while (next use or def) {
            if (!curr_interval) {
                curr_interval = create new interval;
                curr_interval->start = after use or after def;
                if def, add to defs;
            }
            else if (next is a use) {
                curr_interval->end = this use;
                add this use to curr_interval->uses;

                if (curr_interval size < MIN_SPLIT_INTERVAL_SIZE) {
                    free_live_interval(curr_interval);
                    curr_interval = NULL;
                    continue;
                }

                /* Assess reg pressure during curr interval.
                 * If reg pressure is high, carve out this
                 * interval. */
                bool pres = true;
                for (uint8_t r = 0; r < NUM_REG; r++) {
                    if (!has_interference1(curr_interval, c->reg_intervals[r])) {
                        pres = false;
                        break;
                    }
                }
                if (pres) add curr_interval to split_intervals;
                curr_interval = NULL;
                
                /* Assess interval after the current use
                 * in the next iteration of the while loop. */
                next use = use;
            }
            else {
                add this def to curr_interval->defs;
            }
        }

        free_live_interval(curr_interval);
    }

    if (!split_intervals->size) goto cleanup;

    SplitProfit sp = calc_gross_profit(info, split_intervals, c);
    int cost = split_intervals->size * 2 * execution_weight;
    sp.est_profit -= cost;

    if (sp.est_profit > 0) {
        res.sp = sp;
        res.type = INTRA_BLOCK;
        res.interval_obj = (void *) split_intervals;
    }

cleanup:
    // TODO: free tmp arrays
    return res;
}

/* Hot loop splitting:
 * For every predecessor to the loop head,
 * if the block has multiple successors,
 * create a new block between the block and
 * the loop head and insert MOV x1, x there; else,
 * if the block has just one successor, which is
 * the loop head, insert MOV before the
 * jump instruction if applicable.
 * For every exit block, i.e., block in the loop
 * that branches out of the loop, if the original
 * variable is live in the exit branch, add a block
 * between the exit block and the successor out of
 * the loop and insert MOV there.
 * block (i.e., block in the loop that can branch out
 * of the loop), note that each block must be a conditional.
 * If the original vreg is live in the exit branch, add a block
 * between the exit block and the successor out of the loop,
 * and insert a reverse MOV x, x1 there. */
void split_around_loop(VarInfo *info, SplitStrategy strategy, PQueue *worklist) {
    /* Create new var and var_info. */
    Var *n_var = create new var in arena;
    VarInfo *n_info = create new var info in arena;
    n_info->var = n_var;
    n_info->intervals = strategy.sp.split_intervals;
    var_to_var_info[n_var] = n_info;

    /* Carve out the split intervals from the old intervals. */
    free_live_interval_set(info->intervals);
    info->intervals = sp.orig_intervals_after_split;

    /* Replace every instance of info->var in the carved out
     * intervals with n_var. */
    for (interval in n_info->intervals) {
        for (each use) {
            for (each vreg used such that vreg.var == info->var) {
                replace with n_var;
            }
        }
        for (each def) {
            if (def lhs.var == info->var) replace with n_var;
        }
    }

    Loop *loop = (Loop *) strategy.interval_obj;

    /* Insert MOV instructions. */
    for (p in loop->header->predecessors) {
        /* Only consider predecessors outside the loop. */
        if (block_in_loop(p, loop)) continue;

        DLL *slots = &c->block_to_slots[p->ind];
        /* Only consider predecessors where info->var is
         * live out. */
        if (!is_live(info->var, slots->tail)) continue;

        Slot *n_slot = mov_insertion(slots->tail, n_var, info->var);

        /* Update live intervals of the old variable. Mark
         * the old variable dead after the MOV insertion. */
        LiveInterval *interval = find_live_interval_at_slot(info->intervals, n_slot->next);
        if (interval->start == n_slot->next) interval->start = n_slot;
        interval->end = n_slot;

        /* Update live intervals of the new variable. Note that
         * the new variable must be live-out by construction. */
        LiveInterval *n_interval = new interval;
        n_interval->start = n_slot->next;
        n_interval->end = p_info->slots.tail;
        insert_live_interval_set(&n_interval, &n_info->intervals);

        /* Update uses, defs. */
        add n_slot->inst to interval->uses;
        add n_slot->inst to n_interval->defs;
    }

    for (l in loop->exits) {
        /* Find the successor outside the loop. The successor
         * must be tagged a critical loop block. */
        Block *s;
        if (l->bl0->type == CRITICAL_LOOP_BLOCK) s = l->bl0;
        else s = l->bl1;

        DLL *slots = &c->block_to_slots[s->ind];

        /* Only consider successors where info->var is live-in. */
        if (!is_live(info->var, slots->head)) continue;

        Slot *n_slot = mov_insertion(slots->head->next, info->var, n_var);

        /* Update live intervals of the old variable. By construction,
         * interval->end must already be greater than or equal to
         * n_slot->next. */
        LiveInterval *interval = find_live_interval_at_slot(info->intervals, n_slot->next);
        interval->start = n_slot->next;

        /* Update live intervals of the new variable. The new variable
         * is live-in and dead after the MOV instruction. */
        LiveInterval *n_interval = new interval;
        n_interval->start = n_slot->prev;
        n_interval->end = n_slot;
        insert_live_interval(&n_interval, &n_info->intervals);

        /* Update uses, defs. */
        add n_slot->inst to interval->defs;
        add n_slot->inst to n_interval->uses;
    }

    push_pq(&n_info, worklist);
}

/* Inter block splitting:
 * For each interval in the strategy, create a new interval
 * set and apply MOV insertions at split points. Push the
 * new interval sets as well as the original background
 * interval set to worklist. */
void split_around_block(VarInfo *info, SplitStrategy strategy, PQueue *worklist) {
    SArray *split_intervals = (SArray *) strategy.interval_obj;

    for (interval in split_intervals) {
        /* Create new var and var_info. */
        Var *n_var = create new var in arena;
        VarInfo *n_info = create new var info in arena;
        interval->var = n_var;
        n_info->var = n_var;
        n_info->intervals = create new interval_set from interval;
        var_to_var_info[n_var] = n_info;

        /* Replace every instance of info->var in the carved out
        * interval with n_var. */
        for (each use in interval) {
            for (each vreg used such that vreg.var == info->var) {
                replace with n_var;
            }
        }
        for (each def) {
            if (def lhs.var == info->var) replace with n_var;
        }

        /* Insert MOV instructions. */
        Slot *slot1 = mov_insertion(interval->start, n_var, info->var);
        Slot *slot2 = mov_insertion(interval->end->next, info->var, n_var);

        /* Update live intervals of the old variable. Only the 
         * first MOV insertion spot requires adjustment. */
        LiveInterval *old_interval1 = find_live_interval_at_slot(
            sp.orig_intervals_after_split,
            slot1->prev
        );
        LiveInterval *old_interval2 = find_live_interval_at_slot(
            sp.orig_intervals_after_split,
            slot2->next
        );
        old_interval1->end = slot1;

        /* Update live intervals of the new variable. Only the
         * second MOV insertion spot requires adjustment. */
        interval->end = slot2;

        /* Update uses, defs. */
        add slot1->inst to old_interval1->uses;
        add slot1->inst to interval->defs;
        add slot2->inst to old_interval2->defs;
        add slot2->inst to interval->uses;

        /* Push n_info to worklist. */
        insert_pqueue(&n_info, worklist);
    }

    /* Carve out the split intervals from the old intervals. */
    free_live_interval_set(info->intervals);
    info->intervals = sp.orig_intervals_after_split;
    insert_pqueue(&info, worklist);
}

/* Intra block splitting:
 * For each interval in the strategy, create a new interval
 * set and apply MOV insertions at split points. Like inter
 * block splitting, the original variable must be live at
 * split points by design. */
void split_within_block(VarInfo *info, SplitStrategy strategy, PQueue *worklist) {
    SArray *split_intervals = (SArray *) strategy.interval_obj;

    for (interval in split_intervals) {
        /* Create new var and var_info. */
        Var *n_var = create new var in arena;
        VarInfo *n_info = create new var info in arena;
        interval->var = n_var;
        n_info->var = n_var;
        n_info->intervals = create new interval_set from interval;
        var_to_var_info[n_var] = n_info;

        /* Replace every instance of info->var in the carved out
        * interval with n_var. */
        for (each use in interval except last one) {
            for (each vreg used such that vreg.var == info->var) {
                replace with n_var;
            }
        }
        for (each def) {
            if (def lhs.var == info->var) replace with n_var;
        }

        /* Insert MOV instructions. */
        Slot *slot1 = mov_insertion(interval->start, n_var, info->var);
        Slot *slot2 = mov_insertion(interval->end, info->var, n_var);

        /* Update live intervals of the old variable. */
        LiveInterval *old_interval1 = find_live_interval_at_slot(
            sp.orig_intervals_after_split,
            slot1->prev
        );
        LiveInterval *old_interval2 = find_live_interval_at_slot(
            sp.orig_intervals_after_split,
            slot2->next->next
        );
        if (!old_interval1) {
            create new interval at slot1;
            push to sp.orig_intervals_after_split;
        }
        else old_interval1->end = slot1;
        if (!old_interval2) {
            create new interval at slot2->next;
            push to sp.orig_intervals_after_split;
        }
        else old_interval2->start = slot2->next;

        /* Update live intervals of the new variable. Only the
         * second MOV insertion spot requires adjustment. */
        interval->end = slot2;

        /* Update uses, defs. */
        add slot1->inst to old_interval1->uses;
        add slot1->inst to interval->defs;
        add slot2->inst to old_interval2->defs;
        add slot2->inst to interval->uses;

        /* Push n_info to worklist. */
        insert_pqueue(&n_info, worklist);
    }

    /* Carve out the split intervals from the old intervals. */
    free_live_interval_set(info->intervals);
    info->intervals = sp.orig_intervals_after_split;
    insert_pqueue(&info, worklist);
}
