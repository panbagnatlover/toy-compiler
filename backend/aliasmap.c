/* Alias analysis.
 * Use discrete offset values.
 * Each pt set represent a different mem(base, offset).
 * 
 * Decision: instead of bitmap, use arena for mem state
 * objects. Use capped dynamic arrays for pt sets.
 * 
 * All raw mem address (e.g., x = 0x12345) is removed
 * from 3ac. x is treated as a global var located at 0x12345,
 * so does not need to account for this situation.
 * Similarly, cannot have x = NULL + y, etc.
 * 
 * All mem objects use discrete offset values.
 * Each mem object can have val_set and pt_set. See
 * example below why that's the case.
 * 
 * Every pt set can have at most 10 distinct bases
 * in addition to the ERR object. Beyond that, widens
 * to ALL_MEM. ALL_MEM includes the ERR memory.
 * 
 * For each base in a pt set, it can have at most
 * 10 offset values in addition to the NAI value
 * in the same pt set. Beyond that, widens to
 * (base, ALL_VAL).
 * 
 * Every val set can have at most 10 distinct values
 * in addition to the NAI value. Beyond that, widens
 * to ALL_VAL. ALL_VAL excludes the NAI value.
 * 
 * Every update to a mem object in the form of (base, val)
 * where val != NAI or ALL_VAL also updates the
 * summary object (base, ALL_VAL).
 * 
 * Note that memory here represents abstract memory rather
 * than actual memory. Therefore, memories with different
 * bases do not "alias" each other, even if their offsets
 * can go outside the field of the base variable.
 * 
 * Lattice for memories:
 * Ordered by alias type: MAY_ALL_MEM < MAY_MEM < MUST_MEM < NO_MEM.
 * Within each alias type, ordered by cardinality of the pt_set.
 * Fold ERR into ALL_MEM because right now we don't need them
 * separate downstream.
 * 
 * Lattice for vals:
 * MAY_NAI < MAY_VAL < MUST_VAL < NO_VAL.
 * MAY_NAI < MUST_NAI < NO_VAL.
 * MAY_ALL_VAL < MAY_VAL.
 * MAY_ALL_VAL_NAI < MAY_ALL_VAL.
 * MAY_ALL_VAL_NAI < MAY_NAI.
 * Within each val type, ordered by cardinality of the val_set.
 * 
 * Widening operator: see example below
    int i = 0;
    while (cond) {
        arr[i] = i;
        i++;
    }
 * Analysis:
 * val(arr, [0]) = [0]
 * val(arr, [0, 1]) = [0, 1]
 * val(arr, [0, 2]) = [0, 2]
 * ...
 * val(arr, ALL_VAL) = ALL_VAL
 * 
 *  int i = 0;
    while (cond) {
        arr[i] = &x;
        i++;
    }
 * Analysis:
 * pt(arr, [0]) = {x}
 * pt(arr, [0, 1]) = {x}
 * ...
 * pt(arr, ALL_VAL) = {x}
 * 
 * In the case of:
 * t = &x + b;
 * if (cond) goto L1
 * goto L2
 * L1: *t = 12 bytes
 * Memory can have both pt or val since we don't restrict
 * type at a memory.
 * 
 * TODO:
 * - insert_pt_set and insert_val_set, vs _op_val and _op_mem:
 * param is copy or reference?
 * - Free temp arrays correctly
 * - custom allocation for mem and val arrays with garbage collection?
 */

#include "aliasmap.h"
#include "inst.h"

void ifunc(void *) {};

void *init_state(void) {
    AliasState *state = malloc(sizeof(AliasState));
    init_array(sizeof(Array), 256, &state->map);  // TODO - Initialize to var pool size
    init_arena(sizeof(MemStateObj), DEFAULT_BUCKET_SIZE, &state->objs);
    return (void *) state;
}

/* Seed ERR_MEM and ALL_MEM. */
void seed_memories(AliasState *state) {
    MemStateObj err;
    err.mem.type = ERR_MEM;
    err.pt_set.pt_type = MUST_MEM;
    err.pt_set.err = true;
    err.pt_set.all = false;
    err.val_set.val_type = MUST_NAI;
    err.val_set.nai = true;
    ArenaRef ref = push_arena(&err, sizeof(MemStateObj), &state->map);
    ((MemStateObj *) ref.ref)->ind = 0;

    MemStateObj all;
    all.mem.type = ALL_MEM;
    all.pt_set.pt_type = MAY_ALL_MEM;
    all.pt_set.all = true;
    all.pt_set.err = true;  // ALL_MEM includes ERR_MEM.
    all.val_set.val_type = MAY_ALL_NAI;
    all.val_set.nai = true;
    all.val_set.vals.all = true;
    ref = push_arena(&all, sizeof(MemStateObj), &state->map);
    ((MemStateObj *) ref.ref)->ind = 1;
}

MemStateObj *get_err_mem(AliasState *state) {
    return (MemStateObj *) state->objs.head->arr;
}

MemStateObj *get_all_mem(AliasState *state) {
    return &((MemStateObj *) state->objs.head->arr)[1];
}

Array *get_base_array(Var *var, AliasState *state) {
    Array *base_arrs = (Array *) state->map.arr;
    return &base_arrs[var->ind];
}

MemStateObj *get_mem(Var *var, Val offset, AliasState *state) {
    Array *base_array = get_base_array(var, state);
    MemStateObj **objs = (MemStateObj **) base_array->arr;
    for (int i = 0; i < base_array->size; i++) {
        if (eq_var(objs[i]->mem.offset, offset)) return objs[i];
    }
    return NULL;
}

/* Assumes mem(var, offset) has not been created. */
// TODO: create_mem and union_pt_set creates a recursive loop.
// Find a way to remove the recursion.
MemStateObj *create_mem(Var *var, Val offset, AliasState *state) {
    MemStateObj obj;
    obj.mem.base = var;
    obj.mem.offset = offset;
    obj.mem.type = MEM;

    obj.pt_set.pt_type = NO_MEM;
    obj.pt_set.err = false;
    obj.pt_set.all = false;

    obj.val_set.val_type = NO_VAL;
    obj.val_set.nai = false;

    /* If offset is ALL_VAL, take the union of pt sets
     * and val sets from existing objs with the same base. */
    if (offset.type == ALL_VAL) {
        Array *base_arr = get_base_array(var, state);
        MemStateObj **objs = (MemStateObj **) base_arr->arr;
        for (int i = 0; i < base_arr->size; i++) {
            union_pt_set(&obj.pt_set, &objs[i]->pt_set);
            union_val_set(&obj.val_set, &objs[i]->val_set);
        }
    }

    /* Push object to arena and set arena index. */
    ArenaRef ref = push_arena(&obj, sizeof(MemStateObj), &state->objs);
    MemStateObj *pushed_obj = (MemStateObj *) ref.ref;
    pushed_obj->ind = state->objs.total_occupied - 1;

    /* Push object to lookup array. */
    Array *base_arr = get_base_array(var, state);
    push_array(&pushed_obj, base_arr);

    return pushed_obj;
}

/* Helper function to insert a mem state obj to a pt set.
 * a->pt_type cannot be NO_MEM. */
bool _insert_pt_set(PointToSet *a, MemStateObj *b, AliasState *state) {
    if (a->pt_type == MAY_ALL_MEM) return false;

    /* If a's has a MUST pt relationship... */
    if (a->pt_type == MUST_MEM) {
        if (a->mems.obj == b) return false;
        /* Lower a's pt relationship to MAY. */
        a->pt_type = MAY_MEM;
        MemStateObj *obj = a->mems.obj;
        init_sarray(sizeof(MemStateObj *), DEFAULT_ARRAY_SIZE, &a->mems.objs);
        insert_sarray(&obj, &a->mems.objs);
    }

    SArray *pt_set = &a->mems.objs;
    MemStateObj **arr = (MemStateObj **) pt_set->arr;

    bool changed = false;

    if (b->mem.type == ALL_MEM) {
        free(pt_set->arr);
        pt_set->arr = NULL;
        a->pt_type = MAY_ALL_MEM;
        a->all = true;
        a->err = true;
        return true;
    }
    if (b->mem.type == ERR_MEM) {
        if (!a->err) {
            changed = true;
            a->err = true;
        }
        return changed;
    }

    /* Count the number of objs in pt set that shares
     * different bases. */
    uint8_t i;
    uint8_t count_base = 0;
    Var *prev_base = NULL;
    Var *curr_base = NULL;
    for (int i = 0; i < pt_set->size; i++) {
        curr_base = arr[i]->mem.base;
        if (curr_base == b->mem.base) break;
        if (curr_base != prev_base) {
            prev_base = curr_base;
            count_base++;
        }
    }
    /* If b's base does not exist in a's pt set, add b. */
    if (i == pt_set->size) {
        /* If a's new base count reaches threshold,
         * widen a's pt set to ALL_MEM. */
        if (count_base == MEM_K_THRES - 1) {
            free(pt_set->arr);
            pt_set->arr = NULL;
            a->pt_type == MAY_ALL_MEM;
            a->all = true;
            a->err = true;
        }
        else insert_sarray(&b, pt_set);
        return true;
    }
    /* If b's base exists in a's pt set and b's offset
     * is ALL_VAL... */
    if (b->mem.offset.type == ALL_VAL) {
        /* If a's base offset is also ALL_VAL, return false. */
        if (arr[i]->mem.offset.type == ALL_VAL) return false;
        /* Else, widen a's base objs to ALL_VAL offset. */
        uint8_t start = i;
        while (i < pt_set->size && arr[i]->mem.base == b->mem.base) i++;
        /* Remove pt set from start + 1 to i index and
         * insert b at index start. */
        remove_sarray(start + 1, i, pt_set);  // TODO: implement
        arr[start] = b;
    }
    /* If b's base exists in a's pt set and b's offset
     * is not ALL_VAL... */
    uint8_t start = i;
    while (i < pt_set->size && arr[i]->mem.base == b->mem.base) {
        /* If b already exists in a, return false. */
        if (eq_val(arr[i]->mem.offset, b->mem.offset)) return false;
        /* If a's obj offset includes ALL_VAL, then b
         * is already included in a. Return false. */
        if (arr[i]->mem.offset.type == ALL_VAL) return false;
        i++;
    }
    /* If a's new offset count reaches threshold,
     * widen the set of objs to the ALL_VAL offset. */
    if (i - start == VAL_K_THRES - 1) {
        /* Remove pt set from start + 1 to i index. */
        remove_sarray(start + 1, i, pt_set);  // TODO: implement
        /* Create a new mem(base, ALL_VAL) obj. */
        Val offset = { ALL_VAL, 0 };
        MemStateObj *all_offset = get_mem(b->mem.base, offset, state);
        if (!all_offset) all_offset = create_mem(b->mem.base, offset, state);
        /* Insert the new obj at index start. */
        arr[start] = all_offset;
        return true;
    }
    /* Otherwise, insert b directly in a's pt set. */
    insert_sarray(&b, pt_set);
    return true;
}

/* Helper function to insert a val to val set.
 * val_set->val_type cannot be NO_VAL. */
bool _insert_val_set(ValSet *a, Val b) {
    if (a->val_type == MAY_ALL_NAI) return false;

    if (a->val_type == MAY_ALL_VAL) {
        if (b.type != NAI) return false;
        a->val_type = MAY_ALL_NAI;
        a->nai = true;
    }

    /* If a has a MUST_VAL relationship... */
    if (a->val_type == MUST_VAL) {
        if (eq_val(a->vals.val, b)) return false;
        /* Lower a's val relationship to MAY. */
        a->val_type = MAY_VAL;
        Val v = a->vals.val;
        init_array(sizeof(Val), VAL_K_THRES, &a->vals.vals);
        push_array(&v, &a->vals.vals);
    }
    /* If a has a MUST_NAI relationship... */
    if (a->val_type == MUST_NAI) {
        if (b.type == NAI) return false;
        /* Lower a's pt relationship to MAY. */
        a->val_type = MAY_NAI;
        init_array(sizeof(Val), VAL_K_THRES, &a->vals.vals);
    }

    Array *val_set = &a->vals.vals;
    Val *arr = (Val *) val_set->arr;

    bool changed = false;

    if (b.type == NAI) {
        if (!a->nai) {
            a->nai = true;
            changed = true;
        }
        return changed;
    }
    if (b.type == ALL_VAL) {
        free(val_set->arr);
        val_set->arr = NULL;
        a->vals.all = true;
        if (a->nai) a->val_type = MAY_ALL_NAI;
        else a->val_type = MAY_ALL_VAL;
        return true;
    }

    /* If b already exists in val set, return false. */
    for (int i = 0; i < val_set->size; i++) {
        if (eq_val(b, arr[i])) return false;
    }

    /* If new val set size reaches threshold, widen
     * the val set to ALL_VAL. */
    if (val_set->size == VAL_K_THRES) {
        free(val_set->arr);
        val_set->arr = NULL;
        a->vals.all = true;
        if (a->nai) a->val_type = MAY_ALL_NAI;
        else a->val_type = MAY_ALL_VAL;
        return true;
    }
    /* Otherwise, insert b. */
    push_array(&b, val_set);

    return true;
}

/* Helper function to take the union of two pt sets. */
bool _union_pt_set(PointToSet *a, PointToSet *b, AliasState *state) {
    if (b->pt_type == NO_MEM) return false;

    if (a->pt_type == NO_MEM) {
        a->pt_type = b->pt_type;
        a->all = b->all;
        a->err = b->err;
        if (b->pt_type == MUST_MEM) {
            a->mems.obj = b->mems.obj;
        }
        else if (b->pt_type == MAY_MEM) {
            init_sarray(sizeof(MemStateObj *), b->mems.objs.size, &a->mems.objs);
            // TODO: copy things one by one
        }
        return true;
    }

    if (b->pt_type == MAY_ALL_MEM) {
        MemStateObj *obj = get_all_mem(state);
        return _insert_pt_set(a, obj, state);
    }

    if (b->pt_type == MUST_MEM) {
        return _insert_pt_set(a, b->mems.obj, state);
    }

    SArray *pt_set = &b->mems.objs;
    MemStateObj **arr = (MemStateObj **) pt_set->arr;

    bool changed = false;

    for (int i = 0; i < pt_set->size; i++) {
        changed = changed || _insert_pt_set(a, arr[i], state);  
    }

    return changed;
}

/* Helper function to take the union of two val sets. */
bool _union_val_set(ValSet *a, ValSet *b) {
    if (b->val_type == NO_VAL) return false;

    if (a->val_type == NO_VAL) {
        a->val_type = b->val_type;
        a->nai = b->nai;
        if (b->val_type == MAY_ALL_VAL || b->val_type == MAY_ALL_NAI)
            a->vals.all = true;
        else if (b->val_type == MUST_VAL)
            a->vals.val = b->vals.val;
        else if (b->val_type == MAY_VAL || b->val_type == MAY_NAI) {
            init_array(sizeof(Val), VAL_K_THRES, &a->vals.vals);
            // TODO: copy one by one
        }
        return true;
    }

    bool changed = false;

    if (b->val_type == MAY_ALL_NAI || b->val_type == MAY_ALL_VAL) {
        Val tmp = { ALL_VAL, 0 };
        changed = _insert_val_set(a, tmp);
    }

    if (b->val_type == MAY_ALL_NAI || b->val_type == MAY_NAI || b->val_type == MUST_NAI) {
        Val tmp = { NAI, 0 };
        changed = _insert_val_set(a, tmp);
    }

    Array *val_set = &b->vals.vals;
    Val *arr = (Val *) val_set->arr;

    for (int i = 0; i < val_set->size; i++) {
        changed = changed || _insert_val_set(a, arr[i]);
    }

    return changed;
}

bool meet_pt_set(MemStateObj *a, MemStateObj *b, AliasState *state) {
    if (a == b) return false;

    /* Make ERR_MEM and ALL_MEM read only. */
    if (a == get_all_mem(state) || a == get_err_mem(state)) return false;

    bool changed = _union_pt_set(&a->pt_set, &b->pt_set, state);

    /* Lazily update summary. If pt(a, b) is updated,
     * need to update the pt set of (a, ALL_VAL) if it exists. */
    if (changed && a->mem.type == MEM && a->mem.offset.type != ALL_VAL) {
        Val all = { ALL_VAL, 0 };
        MemStateObj *summary = get_mem(a->mem.base, all, state);
        if (summary) changed = meet_pt_set(summary, a, state);
    }

    return changed;
}

bool meet_val_set(MemStateObj *a, MemStateObj *b, AliasState *state) {
    if (a == b) return false;

    /* Make ERR_MEM and ALL_MEM read only. */
    if (a == get_all_mem(state) || a == get_err_mem(state)) return false;

    bool changed = _union_val_set(&a->val_set, &b->val_set);

    /* Lazily update summary. If val(a, b) is updated,
     * need to update the val set of (a, ALL_VAL). */
    if (changed && a->mem.type == MEM && a->mem.offset.type != ALL_VAL) {
        Val all = { ALL_VAL, 0 };
        MemStateObj *summary = get_mem(a->mem.base, all, state);
        if (summary) changed = meet_val_set(summary, a, state);
    }

    return changed;
}

/* Transfer function for x = y: pt(x) = pt(x) meet pt(y). */
bool tf_copy(Inst *inst, AliasState *state) {
    bool changed = false;

    Operand lhs = inst->lhs;
    Operand rhs = inst->rhs;

    /* Get LHS's memory object. */
    Val offset = { VAL, 0 };
    MemStateObj *l = get_mem(lhs.var, offset, state);
    if (!l) {
        changed = true;
        l = create_mem(lhs.var, offset, state);
    }

    if (rhs.type == CONST) {
        /* Create a temp memory object. */
        MemStateObj t;
        t.pt_set.pt_type = MUST_MEM;
        t.pt_set.err = true;
        t.pt_set.all = false;

        if (rhs.constant.type == INT) {
            t.val_set.val_type = MUST_VAL;
            t.val_set.vals.val = { VAL, rhs.constant.value };
        }
        else {
            t.val_set.val_type = MUST_NAI;
            t.val_set.nai = true;
        }

        changed = changed || meet_pt_set(l, &t, state);
        changed = changed || meet_val_set(l, &t, state);
    }
    else {
        /* Get RHS's memory object. */
        MemStateObj *r = get_mem(rhs.var, offset, state);
        if (!r) {
            changed = true;
            r = create_mem(rhs.var, offset, state);
        }

        changed = changed || meet_pt_set(l, r, state);
        changed = changed || meet_val_set(l, r, state);
    }

    return changed;
}

/* Transfer function for x = &y: pt(x) = pt(x) meet MUST {x}. */
bool tf_addr(Inst *inst, AliasState *state) {
    bool changed = false;

    Operand lhs = inst->lhs;
    Operand rhs = inst->rhs;

    /* Get LHS's memory object. */
    Val offset = { VAL, 0 };
    MemStateObj *l = get_mem(lhs.var, offset, state);
    if (!l) {
        changed = true;
        l = create_mem(lhs.var, offset, state);
    }

    /* Get RHS's memory object. */
    MemStateObj *r = get_mem(rhs.var, offset, state);
    if (!r) {
        changed = true;
        r = create_mem(rhs.var, offset, state);
    }

    /* Create a temp memory object with MUST {x} pt set
     * and MUST_NAI val set. */
    MemStateObj t;
    t.pt_set.pt_type = MUST_MEM;
    t.pt_set.all = false;
    t.pt_set.err = false;
    t.pt_set.mems.obj = r;
    t.val_set.val_type = MUST_NAI;
    t.val_set.nai = true;

    changed = changed || meet_pt_set(l, &t, state);
    changed = changed || meet_val_set(l, &t, state);

    return changed;
}

/* Helper function to lower MUST relationships to
 * MAY relationships. */
bool _must_to_may(MemStateObj *l) {
    bool changed = false;
    if (l->pt_set.pt_type == MUST_MEM) {
        changed = true;
        l->pt_set.pt_type = MAY_MEM;
        if (!l->pt_set.err) {
            MemStateObj *obj = l->pt_set.mems.obj;
            init_array(sizeof(MemStateObj *), DEFAULT_ARRAY_SIZE, &l->pt_set.mems.objs);
            push_array(&obj, &l->pt_set.mems.objs);
        }
    }
    if (l->val_set.val_type == MUST_VAL) {
        changed = true;
        l->val_set.val_type = MAY_VAL;
        Val v = l->val_set.vals.val;
        init_array(sizeof(Val), VAL_K_THRES, &l->val_set.vals.vals);
        push_array(&v, &l->val_set.vals.vals);
    }
    if (l->val_set.val_type == MUST_NAI) {
        changed = true;
        l->val_set.val_type = MAY_NAI;
        init_array(sizeof(Val), VAL_K_THRES, &l->val_set.vals.vals);
    }
    return changed;
}

/* Transfer function for x = *y:
 * If pt(y) MUST= q, pt(q) MUST= p, pt(x) = pt(x) meet MUST {p}.
 * If pt(y) MAY= q, pt(q) MUST= p, pt(x) = pt(x) meet MAY {p}.
 * Else, pt(x) = pt(x) meet pt(q) for all q in pt(y). */
bool tf_rhs_deref(Inst *inst, AliasState *state) {
    bool changed = false;

    Operand lhs = inst->lhs;
    Operand rhs = inst->rhs;

    /* Get LHS's memory object. */
    Val offset = { VAL, 0 };
    MemStateObj *l = get_mem(lhs.var, offset, state);
    if (!l) {
        changed = true;
        l = create_mem(lhs.var, offset, state);
    }

    /* Get RHS's memory object. */
    MemStateObj *r = get_mem(rhs.var, offset, state);
    if (!r) {
        changed = true;
        r = create_mem(rhs.var, offset, state);
    }

    /* If rhs pt set has not been processed yet,
     * leave lhs unchanged. */
    if (r->pt_set.pt_type == NO_MEM) return false;

    if (r->pt_set.pt_type == MUST_MEM) {
        MemStateObj *q;
        if (r->pt_set.err) q = get_err_mem(state);
        else q = r->pt_set.mems.obj;
        changed = changed || meet_pt_set(l, q, state);
        changed = changed || val_pt_set(l, q, state);
    }
    else if (r->pt_set.pt_type == MAY_ALL_MEM) {
        MemStateObj *q = get_all_mem(state);
        changed = changed || meet_pt_set(l, q, state);
        changed = changed || val_pt_set(l, q, state);
    }
    else {
        Array *pt_set = &r->pt_set.mems.objs;
        MemStateObj **arr = (MemStateObj **) pt_set->arr;

        for (int i = 0; i < pt_set->size; i++) {
            changed = changed || meet_pt_set(l, arr[i], state);
            changed = changed || val_pt_set(l, arr[i], state);
        }

        /* if pt(lhs) has a MUST relationship, and
         * pt(rhs) has a MAY relationship to one obj
         * only, and pt(obj) has a MUST relationship,
         * pt(lhs) U pt(obj) may have a MUST relationship.
         * In this case, lower the MUST to MAY. */
        changed = changed || _must_to_may(l);
    }

    return changed;
}

bool _tf_lhs_deref_helper(MemStateObj *q, MemStateObj *r, AliasState *state) {
    bool changed = meet_pt_set(q, r, state);
    changed = changed || meet_val_set(q, r, state);

    /* Lower all MUST relationships to MAY
     * relationships. */
    if (q->pt_set.pt_type == MUST_MEM) {
        changed = true;
        q->pt_set.pt_type = MAY_MEM;
    }
    if (q->val_set.val_type == MUST_VAL) {
        changed = true;
        q->val_set.val_type = MAY_VAL;
    }
    if (q->val_set.val_type == MUST_NAI) {
        changed = true;
        q->val_set.val_type = MAY_NAI;
    }
    return changed;
}

/* Transfer function for *x = y:
 * If pt(x) MUST= q, pt(y) MUST= p, pt(q) = pt(q) meet MUST {p}.
 * If pt(x) MAY= q, pt(y) MUST= p, pt(q) = pt(q) meet MAY {p}.
 * Else, pt(q) = pt(q) meet pt(y) for all q in pt(x). */
bool tf_lhs_deref(Inst *inst, AliasState *state) {
    bool changed = false;

    Operand lhs = inst->lhs;
    Operand rhs = inst->rhs;

    /* Get LHS's memory object. */
    Val offset = { VAL, 0 };
    MemStateObj *l = get_mem(lhs.var, offset, state);
    if (!l) {
        changed = true;
        l = create_mem(lhs.var, offset, state);
    }

    /* Get RHS's memory object. */
    MemStateObj *r = get_mem(rhs.var, offset, state);
    if (!r) {
        changed = true;
        r = create_mem(rhs.var, offset, state);
    }

    /* If lhs pt set has not been processed yet,
     * leave unchanged. */
    if (l->pt_set.pt_type == NO_MEM) return false;

    if (l->pt_set.pt_type == MUST_MEM) {
        if (l->pt_set.err) return false;
        MemStateObj *q = (MemStateObj *) l->pt_set.mems.obj;
        changed = changed || meet_pt_set(q, r, state);
        changed = changed || val_pt_set(q, r, state);
    }
    /* If pt(x) = ALL_MEM, pt(obj) = pt(obj) meet MAY pt(y) for
     * all existing mem state objs. Same for val(q). */
    else if (l->pt_set.pt_type == MAY_ALL_MEM) {
        for (all mem state objs q in arena) {
            changed = changed || meet_pt_set(q, r, state);
            changed = changed || meet_val_set(q, r, state);
            /* if pt(lhs) has a MAY relationship to one obj
             * only, and pt(obj) has a MUST relationship,
             * and pt(rhs) has a MUST relationship,
             * pt(obj) U pt(rhs) may have a MUST relationship.
             * In this case, lower the MUST to MAY. */
            changed = changed || _must_to_may(q);
        }
    }
    else {
        Array *pt_set = &l->pt_set.mems.objs;
        MemStateObj **arr = (MemStateObj **) pt_set->arr;

        uint8_t base_count = 0;
        Var *bases[MEM_K_THRES];
        for (int i = 0; i < pt_set->size; i++) {
            /* For all q in pt(x), if q = mem(base, ALL_VAL),
             * the pt(p) = pt(p) meet MAY pt(y) for all p
             * sharing the same base as q. Same for val(p).
             * Keep track of all bases with ALL_VAL offset
             * to be processed later. */
            if (arr[i]->mem.offset.type == ALL_VAL) {
                bases[base_count] = arr[i]->mem.base;
                base_count++;
                continue;
            }
            changed = changed || meet_pt_set(arr[i], r, state);
            changed = changed || meet_val_set(arr[i], r, state);
            changed = changed || _must_to_may(arr[i]);
        }
        /* Process marked mem state objs. */
        Array *map = (Array *) state->map.arr;
        for (int i = 0; i < base_count; i++) {
            Array *base_array = &map[bases[i]->ind];
            MemStateObj **arr = (MemStateObj **) base_array->arr;

            for (int j = 0; j < base_array->size; j++) {
                changed = changed || meet_pt_set(arr[i], r, state);
                changed = changed || meet_val_set(arr[i], r, state);
                changed = changed || _must_to_may(arr[i]);
            }
        }
    }

    return changed;
}

/* Helper function to create a new pt set from Memory op Value. */
void _op_mem(
    PointToSet *a,
    ValSet *b,
    Op op,
    PointToSet *ret,
    bool *changed,
    AliasState *state
) {
    if (a->pt_type == NO_MEM || b->val_type == NO_VAL) {
        ret->pt_type = NO_MEM;
        ret->all = false;
        ret->err = false;
    }
    else if (
        (a->pt_type == MUST_MEM && a->err)
        || b->val_type == MUST_NAI
    ) {
        ret->pt_type = MUST_MEM;
        ret->err = true;
        ret->all = false;
    }
    else if (a->pt_type == MAY_ALL_MEM) {
        ret->pt_type = MAY_ALL_MEM;
        ret->err = true;
        ret->all = true;
    }
    else if (a->pt_type == MUST_MEM) {
        MemStateObj *obj = a->mems.obj;

        if (b->val_type == MUST_VAL) {
            ret->pt_type = MUST_MEM;

            Val offset = { VAL, obj->mem.offset op b->vals.val };
            MemStateObj *new = get_mem(obj->mem.base, offset, state);
            if (!new) {
                *changed = true;
                new = create_mem(obj->mem.base, offset, state);
            }

            ret->err = false;
            ret->all = false;
            ret->mems.obj = new;
        }
        else {
            ret->pt_type = MAY_MEM;
            init_sarray(sizeof(MemStateObj *), DEFAULT_ARRAY_SIZE, &ret->mems.objs);

            /* Memory op NAI -> ERR. */
            if (b->nai) ret->err = true;

            /* Memory op ALL_VAL -> (base, ALL_VAL). */
            if (b->val_type == MAY_ALL_VAL || b->val_type == MAY_ALL_NAI) {
                Val offset = { ALL_VAL, 0 };
                MemStateObj *new = get_mem(obj->mem.base, offset, state);
                if (!new) {
                    *changed = true;
                    new = create_mem(obj->mem.base, offset, state);
                }
                _insert_pt_set(ret, new, state);
                return;
            }

            Array *val_set = &b->vals.vals;
            Val *arr = (Val *) val_set->arr;

            for (int i = 0; i < val_set->size; i++) {
                Val offset = { VAL, obj->mem.offset op arr[i].value };
                MemStateObj *new = get_mem(obj->mem.base, offset, state);
                if (!new) {
                    *changed = true;
                    new = create_mem(obj->mem.base, offset, state);
                }
                _insert_pt_set(ret, new, state);
            }
        }
    }
    else {
        ret->pt_type = MAY_MEM;
        init_sarray(sizeof(MemStateObj *), DEFAULT_ARRAY_SIZE, &ret->mems.objs);

        /* ERR op val -> ERR. Memory op NAI -> ERR. */
        if (a->err || b->nai) ret->err = true;

        Array *pt_set = &a->mems.objs;
        MemStateObj **mem_arr = (MemStateObj **) pt_set->arr;

        if (b->val_type == MUST_VAL) {
            Val v = b->vals.val;
            for (int i = 0; i < pt_set->size; i++) {
                Val offset = { VAL, mem_arr[i]->mem.offset op v };
                MemStateObj *new = get_mem(mem_arr[i]->mem.base, offset, state);
                if (!new) {
                    *changed = true;
                    new = create_mem(mem_arr[i]->mem.base, offset, state);
                }
                _insert_pt_set(ret, new, state);
            }
            return;
        }

        Array *val_set = &b->vals.vals;
        Val *val_arr = (Val *) val_set->arr;

        for (int i = 0; i < pt_set->size; i++) {
            for (int j = 0; j < val_set->size; j++) {
                Val v = val_arr[j];
                Val offset = { VAL, mem_arr[i]->mem.offset op v };
                MemStateObj *new = get_mem(mem_arr[i]->mem.base, offset, state);
                if (!new) {
                    *changed = true;
                    new = create_mem(mem_arr[i]->mem.base, offset, state);
                }
                _insert_pt_set(ret, new, state);
            }
        }
    }
}

void _op_val(ValSet *a, ValSet *b, Op op, ValSet *ret) {
    if (a->val_type == NO_VAL || b->val_type == NO_VAL) {
        ret->val_type = NO_VAL;
        ret->nai = false;
        return;
    }
    else if (a->val_type == MUST_NAI || b->val_type == MUST_NAI) {
        ret->val_type = MUST_NAI;
        ret->nai = true;
        return;
    }
    else if (a->val_type == MAY_ALL_NAI || b->val_type == MAY_ALL_NAI) {
        ret->val_type = MAY_ALL_NAI;
        ret->nai = true;
        ret->vals.all = true;
        return;
    }
    else if (a->val_type == MAY_ALL_VAL || b->val_type == MAY_ALL_VAL) {
        if (a->nai || b->nai) {
            ret->val_type = MAY_ALL_NAI;
            ret->nai = true;
            ret->vals.all = true;
        }
        else {
            ret->val_type = MAY_ALL_VAL;
            ret->nai = false;
            ret->vals.all = true;
        }
        return;
    }
    else if (a->val_type == MUST_VAL && b->val_type == MUST_VAL) {
        ret->val_type = MUST_VAL;
        ret->nai = false;
        Val v1 = a->vals.val;
        Val v2 = b->vals.val;
        ret->vals.val = v1.value op v2.value;
        return;
    }

    /* Val op NAI -> NAI. */
    if (a->nai || b->nai) {
        ret->nai = true;
        ret->val_type = MAY_NAI;
    }
    else ret->val_type = MAY_VAL;

    init_sarray(sizeof(Val), VAL_K_THRES, &ret->vals.vals);

    if (a->val_type == MUST_VAL) {
        Val v = a->vals.val;
        Array *vals = &b->vals.vals;
        Val *arr = (Val *) vals->arr;
        for (int i = 0; i < vals->size; i++) {
            Val value = { VAL, arr[i].value op v };
            _insert_val_set(ret, value);
        }
    }
    else if (b->val_type == MUST_VAL) {
        Val v = b->vals.val;
        Array *vals = &a->vals.vals;
        Val *arr = (Val *) vals->arr;
        for (int i = 0; i < vals->size; i++) {
            Val value = { VAL, arr[i].value op v };
            _insert_val_set(ret, value);
        }
    }
    else {
        Array *a_vals = &a->vals.vals;
        Array *a_arr = (Val *) a_vals->arr;
        Array *b_vals = &b->vals.vals;
        Array *b_arr = (Val *) b_vals->arr;
        for (int i = 0; i < a_vals->size; i++) {
            for (int j = 0; j < b_vals->size; j++) {
                Val value = { VAL, a_arr[i].value op b_arr[j].value };
                _insert_val_set(ret, value);
            }
        }
    }
}

/* Transfer function for x = y op z:
 * Needs to handle the case where y has mem type and
 * z has int type, y has int type and z has mem type,
 * and both are int types. Note that since y, z represent
 * operands, y or z must have mem type, or both have
 * non-mem types. */
bool tf_arith(Inst *inst, AliasState *state) {
    bool changed = false;

    Operand lhs = inst->lhs;
    Operand rhs1 = inst->rhs1;
    Operand rhs2 = inst->rhs2;
    Op op = inst->op;

    /* Get LHS's memory object. */
    Val offset = { VAL, 0 };
    MemStateObj *l = get_mem(lhs.var, offset, state);
    if (!l) {
        changed = true;
        l = create_mem(lhs.var, offset, state);
    }

    MemStateObj t;
    t.pt_set.pt_type = NO_MEM;
    t.val_set.val_type = NO_VAL;

    /* If both rhs operands are constants... */
    if (rhs1.type == CONST && rhs2.type == CONST) {
        t.pt_set.pt_type = MUST_MEM;
        t.pt_set.err = true;
        t.pt_set.all = false;

        if (rhs1.constant.type == INT && rhs2.constant.type == INT) {
            t.val_set.val_type = MUST_VAL;
            t.val_set.nai = false;
            Val val = { VAL, rhs1.constant.value op rhs2.constant.value };
            t.val_set.vals.val = val;
        }
        else {
            t.val_set.val_type = MUST_NAI;
            t.val_set.nai = true;
        }
    }
    /* If either rhs operand is a constant... */
    else if (rhs1.type == CONST || rhs2.type == CONST) {
        Operand c = rhs1.type == CONST ? rhs1 : rhs2;
        Operand v = rhs1.type == CONST ? rhs2 : rhs1;

        if (c.constant.type != INT) {
            t.val_set.val_type = MUST_NAI;
            t.val_set.nai = true;
        }
        else {
            MemStateObj *obj = get_mem(v.var, offset, state);
            if (!obj) {
                obj = create_mem(v.var, offset, state);
                changed = true;
            }

            /* Create a tmp val set based on the constant's value. */
            ValSet c_set;
            c_set.val_type = MUST_VAL;
            c_set.nai = false;
            Val c_val = { VAL, c.constant.value };
            c_set.vals.val = c_val;

            _op_mem(&obj->pt_set, &c_set, op, &t.pt_set, &changed, state);
            _op_val(&obj->val_set, &c_set, op, &t.val_set);
        }
    }
    /* Else if both rhs vars are variables... */
    else {
        // TODO: in frontend, if mem op int, mem must be the
        // first operand. Disallow mem op mem.
        /* Since memory and memory operations are untyped
         * in our construction, the following scenario can
         * technically happen:
         * int b; int c;
         * a = b + c;
         * p = &b;
         * *p = &x;
         * In this case, we write the address of x to
         * b's location. In our framing, pt(mem(b)) = {x}
         * despite b having type int. However, we do
         * prevent c from operating like a pointer in
         * a = b + c. Should c = &x occur, we still
         * treat c as a non-memory operand. */
        MemStateObj *r1 = get_mem(rhs1.var, offset, state);
        if (!r1) {
            r1 = create_mem(rhs1.var, offset, state);
            changed = true;
        }

        MemStateObj *r2 = get_mem(rhs2.var, offset, state);
        if (!r2) {
            r2 = create_mem(rhs2.var, offset, state);
            changed = true;
        }

        _op_mem(&r1->pt_set, &r2->val_set, op, &t.pt_set, &changed, state);
        _op_val(&r1->val_set, &r2->val_set, op, &t.val_set);
    }

    changed = changed || meet_pt_set(l, &t, state);
    changed = changed || meet_val_set(l, &t, state);

    /* Free tmp arrays if t has MAY relationships. */
    if (t.pt_set.pt_type == MAY_MEM) {
        free(t.pt_set.mems.objs.arr);
    }
    if (t.val_set.val_type == MAY_NAI || t.val_set.val_type == MAY_VAL) {
        free(&t.val_set.vals.vals);
    }

    return changed;
}

bool tf(Block *block, void *state) {
    Block *b = (Block *) block;
    AliasState *s = (AliasState *) state;

    bool changed = false;

    for (inst in b->insts) {
        switch (inst->type) {
            case INST_COPY:
                changed = changed || tf_copy(inst, s);
                break;
            case INST_ADDR:
                changed = changed || tf_addr(inst, s);
                break;
            case INST_RHS_DEREF:
                changed = changed || tf_rhs_deref(inst, s);
                break;
            case INST_LHS_DEREF:
                changed = changed || tf_lhs_deref(inst, s);
                break;
            case INST_ARITH:
                changed = changed || tf_arith(inst, s);
                break;
            // TODO: other inst types
            default:
        }
    }

    return changed;
}

AliasState *alias_analysis(Array *blocks) {
    void *state = dfa_generic(blocks, init_state, tf);
    return (AliasState *) state;
}
