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
 * TODO: b tree?
 */

#include "arena.h"
#include "array.h"
#include "pqueue.h"
#include "inst.h"
#include "block.h"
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

    Arena loop_info;
    Array loop_to_info;

    Arena block_info;
    /* Block * -> BlockInfo *.
     * Use a dict because block arena can expand in size
     * as new blocksa re created from hot loop splitting. */
    Dict block_to_info;
} RegAllocContext;

typedef struct {
    DLLElem *prev;
    DLLElem *next;
    size_t ind;  // Represents local order in a block.
    Inst *inst;  // The instruction right after the slot.
} Slot;

// TODO: sorted array of intervals, name it TBD

typedef struct {
    Slot *start;
    Slot *end;
    Block *block;
    Var *var;
    Array uses;  // fixed at 6
    Array defs;  // fixed at 6
} LiveInterval;

typedef struct {
    enum { NO_SPLIT, HOT_LOOP, INTER_BLOCK, INTRA_BLOCK } type;
    int profit;
    void *interval_obj;
} SplitStrategy;

// Reg -> interval assignment mapping
TBD *reg_intervals[NUM_REG]; // TODO - cranelift uses a btree

typedef struct {
    Var *var;
    TBD intervals;  // Live intervals for a var
    Reg assigned_reg;  // 0 = spill
    int spill_weight;  // SIZE_MAX = unset
} VarInfo;

typedef struct {
    DLL slots;
    Loop *loop;  // Innermost loop
} BlockInfo;

typedef struct {
    Loop *loop;
    Block *header;
    TBD intervals;
    int execution_weight;
} LoopInfo;

void insert_live_interval_set(TBD *array, LiveInterval *interval) {

}

void remove_live_interval_set(TBD *array, LiveInterval *interval) {

}

/* Returns true if l1 comprises l2. */
bool comprise_live_interval_set(TBD *l1, TBD *l2) {

}

/* Returns true if two live intervals interfere. */
bool has_interference_ii(LiveInterval *i1, LiveInterval *i2) {
    if (!i1 || !i2) return false;
    if (i1->block != i2->block) return false;
    return i1->end->ind >= i2->start->ind && i1->start->ind <= i2->end->ind;
}

/* Returns true if two live interval sets interfere. */
bool has_interference_ss(TBD *r1, TBD *r2) {
    // TODO
}

/* Returns true if a live interval set interferes with a live interval. */
bool has_interference_si(TBD *lr, LiveInterval *interval) {

}

/* Given a VarInfo and an interval set, find the set of
 * VarInfo's that interfere with the interval. */
Array *query_interference_vs(VarInfo *info, TBD *l) {
    // TODO
}

/* Given two live interval sets l1 and l2, find all interfering
 * live intervals. */
TBD *query_interference_ss(TBD *l1, TBD *l2) {
    Set<LiveRange *>ranges;

    for each interval in lr {
        /* TODO - quickly find location in reg range that
         * matches with interval.start, then
         * continuing to walk until an interval intersects or
         * reg_interval.start >= interval.end */
        Array<Interval> intervals = query_interference(occupied[r], interval);
        for (interval in intervals) {
            ranges.add(interval var range);
        }
    }

    return ranges;
}

TBD *query_interference_si(TBD *lr, LiveInterval *interval) {

}

/* Split v2 from v1 and save the result to v3. */
// TODO: tag new use or def
void try_split_live_intervals(VarInfo *v1, VarInfo *v2, VarInfo *v3) {

}

/* TODO: Split v2 from v1. Update v1 in place. Replace
 * every instance of v1->var in the carved out intervals
 * with v2->var. Tag uses and defs. */
void split_live_intervals(VarInfo *v1, VarInfo *v2) {
    // TODO
    for (every interval) {
        Slot *slot = interval->start;
        while (slot != end->next) {
            if (slot->inst) {
                if (used vreg in slot->inst where vreg.var == info->var) {
                    rewrite vreg with n_var;
                    if not already, push_array(&slot->inst, &interval->uses);
                }
                if (def vreg in slot->inst where vreg.var == info->var) {
                    rewrite vreg with n_var;
                    push_array(&slot->inst, &interval->defs);
                }
            }
            slot = slot->next;
        }
    }
}

int priority_func(VarInfo *info) {
    /* TODO: Take into account spill cost, loop
     * depth, number of uses / defs, range size, etc. */
}

/* Given live intervals, find a free reg that can fit
 * the live intervals. */
// TODO - consider better search method than linear?
Reg find_free_reg(TBD *lr, Array *reg_intervals) {
    for (uint8_t r = 0; r < NUM_REG; r++) {
        if (has_interference_ss(lr, reg_intervals[r]))
            continue;
        return (Reg) r;
    }
    return SPILLED;
}

LiveInterval *find_live_interval_at_slot(VarInfo *info, Slot *slot) {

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
 * For other variables, live range does not change.
 * Slots n, 3, 4 are reindexed. */
// TODO: need a sentinel for live-in for all blocks.
// variables live-in need to have interval starting at the
// live-in block. Sentinel is needed in case of inserting
// MOV as the first instruction.
Slot *mov_insertion(Slot *slot, VarInfo *info) {
    /* Validate that the insertion point is not the live-in
     * slot. */
    if (!slot->prev) raise error;

    /* Validate that the variable for interval splitting
     * is live at the split slot. */
    if (!is_live(info->var, slot)) raise error;

    /* Create MOV instruction and slot object. */
    Inst *n_inst = create a new MOV instruction;
    Slot *n_slot = create a new Slot;
    n_slot->inst = n_inst;
    inst_to_slot[inst] = n_slot;

    insert_dll_elem(n_inst, slot->inst, &slot->inst->block->insts);
    insert_dll_elem(n_slot, slot, &block_info[slot->inst->block]->slots);

    /* Renumber subsequent slots. */
    if (!n_slot->prev) n_slot->ind = 0;
    else n_slot->ind = ((Slot *) n_slot->prev)->ind++;
    Slot *curr = n_slot->next;
    Slot *prev = n_slot;
    while (curr && curr->ind == prev->ind) {
        curr->ind++;
        prev = curr;
        curr = curr->next;
    }
    return n_slot;
}

void allocation(Array *blocks, LivenessDFAObject *objs) {
    // TODO: precolor
    if (NUM_REG - precolored_regs < MAX_OPERAND) raise error;

    RegAllocContext *c = init_reg_alloc_context();

    /* Create live intervals and slots. */
    init_alloc(blocks, objs, c);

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
        Reg reg = find_free_reg(info->intervals, reg_intervals);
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
                Array *var_info_arr = find_interfering_var_info(info, reg_intervals[r]);
                int eviction_cost = 0;

                for (distinct var_info in var_info_arr) {
                    size_t spill_weight = calc_spill_weight(var_info);
                    if (spill_weight == SIZE_MAX) {
                        eviction_cost = SIZE_MAX;
                        break;
                    }
                    eviction_cost += calc_spill_weight(var_info);
                }

                if (eviction_cost < calc_spill_weight(info)) {
                    for (distinct var_info in var_info_arr) {
                        var_info->assigned_reg = REG_NA;
                        push_pq(&var_info, &worklist);
                    }
                    info->assigned_reg = (Reg) r;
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

        p1 = try_hot_loop_splitting(info);
        p2 = try_inter_block_splitting(info);
        p3 = try_intra_block_splitting(info);
        winner = p1.profit > p2.profit ? p1 : p2;
        winner = winner.profit > p3.profit ? winner : p3;

        if (winner.profit) {
            switch (winner.type) {
                case HOT_LOOP:
                    split_around_loop(info, winner, &worklist);
                    break;
                case INTER_BLOCK:
                    ranges = split_around_block(info, winner);
                    spill background range;
                    push foreground ranges to queue;
                    break;
                case INTRA_BLOCK:
                    ranges = split_within_block(info, winner);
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

    for (info in var_info dict arr) {
        if (!key) continue;
        for (interval in info->intervals) {
            for (each use in interval->uses) {
                replace vreg in use with info->assigned_reg;
            }
            for (each def in interval->defs) {
                replace vreg in def with info->assigned_reg;
            }
        }
    }

cleanup:
    free_reg_alloc_context(c);
}

RegAllocContext *init_reg_alloc_context(void) {
    RegAllocContext *c = malloc(sizeof(RegAllocContext));
    // TODO
    return c;
}

/* Create var info, block info, slots. Populate live intervals
 * for each vreg variable. */
// TODO: uses and defs
void init_alloc(Array *blocks, LivenessDFAObject *objs, RegAllocContext *c) {
    /* Build live intervals from liveness state. */
    Dict *var_to_info;
    Dict *block_to_info;

    for each block {
        /* Create block info. */
        BlockInfo *b_info = create new block info;
        block_to_info[block] = b_info;

        initialize slot based on live out, insert to block_info->slots;

        for each live out var {
            check if var_info already exists, if not, create new;
            create new interval with start = slot, end = slot;
            vreg curr_interval = interval;
        }

        for each instruction {
            update liveness state;
            create new slot, insert front to block_info->slots;
            for each live var in new liveness state {
                check if var_info already exists, if not, create new;
                if (vreg live after and live before) extend start in curr_interval to slot;
                else if (vreg dead after and live before) {
                    create new interval for var; add to var intervals;
                    start slot = slot before; end slot = slot before;
                    vreg curr_interval = interval;
                }
            }
        }

        initialize slot based on live in, insert to block_info->slots;

        /* Live in var must have already existed in the next slot */
        for each live in var {
            extend start in curr_interval to slot;
        }
    }
}

/* Scan all copy instructions and merge non-overlapping
 * intervals. */
// TODO: in inst selection, remove MOV r, r.
void coalescing(Array *blocks, RegAllocContext *c) {
    for (block in blocks) {
        for each inst {
            if (inst is MOV r1, r2) {
                Var *lhs = inst->lhs.var;
                Var *rhs = inst->rhs.var;
                VarInfo *l_info = c->var_to_info[lhs->ind];
                VarInfo *r_info = c->var_to_info[rhs->ind];

                if (
                    overlap_live_interval_set(l_info->intervals, r_info->intervals)
                ) continue;

                /* Merge the rhs variable into the lhs variable. */
                merge_live_intervals(l_info->intervals, r_info->intervals);

                /* Merge defs and uses. */
                Allocate enough space to l_info->uses and defs based on r_info->uses and defs size;
                for (use in r_info->uses) {
                    if (use != the MOV inst) {
                        add use to l_info->uses;
                        replace used RHS var with l_info->var;
                    }
                    else {
                        remove inst from block;
                        remove slot from block dll;
                    }
                }
                for (def in r_info->defs) {
                    add def to l_info->defs;
                    replace defined LHS var with l_info->var;
                }
                c->var_to_info[r_info->var->ind] = NULL;
            }
        }
    }
}

void spilling interval;(VarInfo *info, PQueue *worklist) {
    mark info->var as a stack variable;

    for every use {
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

    for every def {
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

    free var_info, incl. uses, defs, intervals, etc.;
    var_to_info[info->var->ind] = NULL;
}

int calc_spill_weight(VarInfo *info) {
    // TODO: If cached, just return cache

    /* If spill weight is already set to SIZE_MAX,
     * the variable cannot be spilled. */
    if (info->spill_weight == SIZE_MAX) return SIZE_MAX;

    int total = 0;
    for each use {
        total += execution_weight of use->block;
    }
    for each def {
        total += execution_weight of def->block;
    }
    info->spill_weight = total;
    return total;
}

/* Estimate reg pressure of a VarInfo by
 * taking the avg cost of evicting conflicting intervals
 * from an existing register. */
int calc_reg_pressure(VarInfo *info) {
    int total_eviction_cost = 0;
    int total_regs;

    for each reg {
        TBD *intervals = query_interference_vs(info->intervals, reg_intervals);
        if (intervals not empty) total_regs++;
        total_eviction_cost += calc_spill_weight(info);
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
// TODO: update logic for interval sets
int calc_profit_without_mov_insertion(VarInfo *orig, Array *interval_sets) {
    int baseline = calc_spill_weight(orig);

    VarInfo split_info = {orig->var, split_intervals, NO_REG, ...};
    VarInfo new_info;
    try_split_live_intervals(orig, &split_info, &new_info);

    int split_spill_weight = calc_spill_weight(&split_info);
    int split_reg_pressure = calc_reg_pressure(&split_info);
    int new_spill_weight = calc_spill_weight(&new_info);
    int new_reg_pressure = calc_reg_pressure(&new_info);

    int s1 = baseline - (split_spill_weight + new_reg_pressure);
    int s2 = baseline - (new_spill_weight + split_reg_pressure);
    int profit = s1 > s2 ? s1 : s2;

    return profit > 0 ? profit : 0;
}

/* Strategy for hot loop splitting:
 * If a var interval set covers a hot loop completely,
 * try splitting out the hot loop region. If the
 * interval set covers multiple loops, select the loop
 * that yields the greatest profit from splitting. */
SplitStrategy try_hot_loop_splitting(VarInfo *info) {
    SplitStrategy res;
    res.profit = 0;
    res.type = NO_SPLIT;

    for (each interval in info->intervals) {
        get loop;
        if (loop is already assessed) continue;
        if (
            !comprise_live_interval_set(
                info->intervals,
                loop_info->intervals
            )
        ) {
            add loop to assessed;
            continue;
        }
        int tmp_profit = calc_profit_without_mov_insertion(info, interval_sets);
        if (!tmp_profit) continue;

        /* Adjust profit by subtracting the execution weights
         * of predecessors where the variable is live out, and
         * successors where the variable is live in. This is because
         * MOV instructions would be inserted after these predecessors
         * and before these successors, costing 1 cycle for each iteration. */
        for (p in loop->header->predecessors) {
            if (p in loop) continue;

            get slot at live out of p;
            if (is_live(info->var, slot))
                tmp_profit -= execution weight of p;
        }

        for (e in loop->exits) {
            Block *s = e->bl0 out of loop ? e->bl0 : e->bl1;
            get slot at live in of s;
            if (is_live(inf->var, slot))
                tmp_profit -= execution_weight of s;
        }
        if (tmp_profit > res.profit) {
            res.interval_obj = (void *) loop;
            res.profit = tmp_profit;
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
SplitStrategy try_inter_block_splitting(VarInfo *info) {
    SplitStrategy res;
    res.profit = 0;
    res.type = NO_SPLIT;

    int total_uses = 0;
    int total_defs = 0;
    int total_blocks = 0;
    bool has_use = false;
    Block *last_block = NULL;

    for each interval {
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
    Array *interval_sets;

    for (each interval) {
        if (interval size < MIN_SPLIT_INTERVAL_SIZE) continue;
        if (interval does not cover entire block and have use or def) {
            continue;
        }

        LiveInterval *interval = create new interval from first and last use or def;
        cost += (1 + is_live(info->var, slot after last use or def) ? 1 : 0) * execution_weight;

        TBD *intervals = push interval to set;
        push intervals to interval_sets;
    }

    if (!interval_sets->size) {
        free_array(interval_sets);
        return res;
    }

    int profit = calc_profit_without_mov_insertion(info, intervals) - cost;

    if (profit > 0) {
        res.profit = profit;
        res.type = INTER_BLOCK;
        res.interval_obj = (void *) interval_sets;
    }

    return res;
}

/* Strategy for intra block splitting:
 * If local reg pressure is high within a block,
 * carve out an interval for the high pressure
 * region. Note that every split interval can
 * be assigned a new variable. */
SplitStrategy try_intra_block_splitting(VarInfo *info) {
    SplitStrategy res;
    res.profit = 0;
    res.type = NO_SPLIT;

    Array *interval_sets;
    int cost = 0;

    for (each interval) {
        if (interval size < MIN_SPLIT_INTERVAL_SIZE) continue;

        Slot *start = NULL;
        Slot *end = NULL;

        while having next use or def {
            slot = slot after def or before use;
            if (start == SIZE_MAX && slot reg pressure is high) {
                start = slot;
            }
            else if (start != SIZE_MAX && slot reg pressure is low) {
                end = slot;

                LiveInterval new_interval = {start, end, interval->block};
                TBD *intervals = push new_interval to set;
                add uses and defs;
                add intervals to interval_sets;

                cost += (
                    (uses or defs ? 1 : 0) + (is_live(lr_vreg, end) ? 1 : 0)
                ) * execution_weight;

                start = NULL;
            }
        }

        if (start) {
            end = interval end;

            LiveInterval new_interval = {start, end, interval->block};
            TBD *intervals = push new_interval to set;
            add intervals to interval_sets;

            cost += (
                (uses or defs ? 1 : 0) + (is_live(lr->vreg, end) ? 1 : 0)
            ) * execution_weight;
        }
    }

    if (!interval_sets->size) {
        free_array(interval_sets);
        return res;
    }

    int profit = calc_profit_without_mov_insertion(info, interval_sets) - cost;

    if (profit > 0) {
        res.profit = profit;
        res.type = INTRA_BLOCK;
        res.interval_obj = (void *) interval_sets;
    }

    return res;
}

// TODO: tag use def in intervals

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
// TODO: validate interval start and end in sentinel blocks
// TODO: need to add x1 to live in when x is live in successor
// TODO: splitting needs to be careful with live-in, live-out
void split_around_loop(VarInfo *info, SplitStrategy strategy, PQueue *worklist) {
    /* Create new var and var_info. */
    Var *n_var = create new var in arena;
    VarInfo *n_info = create new var info in arena;
    n_info->var = n_var;
    n_info->intervals = strategy.interval_sets[0];
    var_to_var_info[n_var] = n_info;

    /* Carve out the split intervals from the old intervals. */
    split_live_intervals(info, n_info);

    Loop *loop = (Loop *) strategy.interval_obj;
    LoopInfo *loop_info = &loop_to_info[loop->ind];

    /* Insert MOV instructions. */
    for (p in loop_info->header->predecessors) {
        BlockInfo *p_info = block_info[p];
        /* Only consider predecessors outside the loop. */
        if (p->innermost_loop == loop) continue;
        /* Only consider predecessors where info->var is
         * live out. */
        if (!is_live(info->var, p_info->slots.tail)) continue;

        Slot *n_slot = mov_insertion(p_info->slots.tail, n_info);

        /* Update live intervals of the old variable. */
        LiveInterval *interval = find_live_interval_at_slot(info, n_slot->next);
        Slot *old_end = interval->end;
        interval->end = n_slot;

        /* Update live intervals of the new variable. */
        LiveInterval *n_interval = new interval;
        n_interval->start = n_slot->next;
        n_interval->end = old_end;
        insert_live_interval_set(&n_interval, &n_info->intervals);

        /* TODO - update use, def in sorted order, how? */
    }

    // TODO: more or less the same as above
    for (l in loop->exits) {
        Block *s;

        /* Only consider successors outside the loop. */
        if (!contain_loop(loop, l->bl0 loop)) s = l->bl0;
        else s = l->bl1;

        BlockInfo *s_info = block_info[s];

        /* Only consider successors where info->var is live-in. */
        if (!is_live(info->var, s_info->slots.head)) continue;

        Slot *n_slot = mov_insertion(((Slot *) s_info->slots.head)->next, n_info);

        /* Update live intervals of the old variable. */
        LiveInterval *interval = find_live_interval_at_slot(info, n_slot->next);
        Slot *old_end = interval->end;
        interval->end = n_slot;

        /* Update live intervals of the new variable. */
        LiveInterval *n_interval = new interval;
        n_interval->start = n_slot->next;
        n_interval->end = old_end;
        insert_live_interval_set(&n_interval, &n_info->intervals);

        /* TODO - update use, def in sorted order, how? */
    }

    push_pq(&n_info, worklist);
}

// TODO
/* Inter block splitting:
 * For candidate blocks, load before first use
 * or def, and spill after last use. This means, create a new
 * spill range that consists of the block parts being spilled,
 * then for each split candidate block, create a new range. */
void split_around_block(LiveRange *lr, Strategy) {
    for each new range {
        create a new vreg;

        /* Note that each new range consists of one interval
         * by design. */

        if (x live at new interval) insert MOV vreg, x;
        if (x live after new interval) insert MOV x, vreg;

        rewrite x to new vreg in instructions;
        update uses, defs, etc.;
    }
}

// TODO
/* Intra block splitting.
 * Insert MOV at the first interval boundary,
 * then, if original vreg live after the last boundary,
 * insert MOV at the last boundary.
 * No change to live in, live out sets at the block level. */
void split_within_block(LiveRange *lr, strategy) {
    for each new range in strategy {
        for each interval {
            insert MOV x1, x at first splitting point;
            if x live at second splitting point, insert MOV x, x1
            at second splitting point;

            for each instruction in between:
                allocate to new index;
                replace x with x1;
            
            split live range of x for that block:
                end at first splitting point;
                if second splitting point, start after the second MOV;

            /* TODO: update use defs */
        }
    }
}
