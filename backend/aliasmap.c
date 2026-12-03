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

// /* Seed ERR_MEM and ALL_MEM. */
// void seed_memories(AliasState *state) {
//     MemStateObj err;
//     err.mem.type = ERR_MEM;
//     err.pt_set.pt_type = MUST_MEM;
//     err.pt_set.pt_set = state->objs;  // Located at index 0 of arena

//     MemStateObj all;
//     all.mem.type = ALL_MEM;
//     all.pt_set.pt_type = MAY_ALL_MEM;
//     err.pt_set.pt_set = (char *) state->objs->head->arr + sizeof(MemStateObj);  // Located at index 1 of arena

//     push_arena(&err, sizeof(MemStateObj), state->objs->head->arr);
//     push_arena(&all, sizeof(MemStateObj), state->objs->head->arr);
// }

// MemStateObj *get_err_mem(AliasState *state) {
//     return (MemStateObj *) state->objs->head->arr;
// }

// MemStateObj *get_all_mem(AliasState *state) {
//     return &((MemStateObj *) state->objs->head->arr)[1];
// }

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

    /* Push object to arena and set arena index. */
    ArenaRef ref = push_arena(&obj, sizeof(MemStateObj), &state->objs);
    MemStateObj *pushed_obj = (MemStateObj *) ref.ref;
    pushed_obj->ind = state->objs.total_occupied - 1;

    /* Push object to lookup array. */
    Array *base_arr = get_base_array(var, state);
    push_array(&pushed_obj, base_arr);

    return pushed_obj;
}

/* a's pt_type must be MAY_MEM. a's pt_set must be an array. */
bool insert_pt_set(PointToSet *a, MemStateObj *b) {
    if (a->pt_type != MAY_MEM) raise error;

    SArray *pt_set = &a->mems.objs;
    MemStateObj **arr = (MemStateObj **) pt_set->arr;

    bool changed = false;

    if (b->mem.type == ALL_MEM) {
        free_array(pt_set);
        a->pt_set = (void *) b;
        return true;
    }
    if (b->mem.type == ERR_MEM) {
        if (arr[0] != b) {
            changed = true;
            arr[0] = b;
        }
        return changed;
    }

    /* Widen offset values if reaching threshold. */
    uint8_t pt; // TODO - insertion point
    uint8_t ct;
    for (ct = 0; ct < VAL_K_THRES - 2; ct++) {
        if (arr[pt - ct - 1] == b) return false;
        if (arr[pt - ct - 1]->mem.base != b->mem.base) break;
        if (pt - ct == 1) break;
    }
    if (ct == VAL_K_THRES - 2) {
        // TODO - widen to mem(base, ALL_VAL);
        return true;
    }

    insert &b at the right loc;
    return true;
}

/* a->val_set must be an array. With widening. */
bool insert_val_set(ValSet *a, Val b) {
    Array *val_set = a->val_set;
    Val *arr = (Val *) val_set->arr;

    bool changed = false;

    if (b.type == NAI) {
        if (arr[0].type != NAI) {
            arr[0] = b;
            changed = true;
        }
        return changed;
    }
    if (b.type == ALL_VAL) {
        if (arr[1].type != ALL_VAL) {
            arr[1] = b;
            changed = true;
        }
        // TODO: update array size to collapse to 2
        return changed;
    }

    for (int i = 2; i < val_set->size; i++) {
        if (eq_val(b, arr[i])) return false;
    }

    if (val_set->size == VAL_K_THRES) {
        arr[1].type = ALL_VAL;
        // TODO: update array size to collapse to 2
        if (arr[0].type == NAI) a->val_type = MAY_ALL_NAI;
        else a->val_type = MAY_ALL_VAL;
        return true;
    }

    push_array(&b, val_set);
    return true;
}

bool union_pt_set(PointToSet *a, PointToSet *b) {
    Array *pt_set = (Array *) b->pt_set;
    MemStateObj **arr = (MemStateObj **) pt_set->arr;

    bool changed = false;

    for (int i = 0; i < pt_set->size; i++) {
        changed = changed || insert_pt_set(a, arr[i]);  
    }

    return changed;
}

bool union_val_set(ValSet *a, ValSet *b) {
    Array *val_set = (Array *) b->val_set;
    Val *arr = (Val *) val_set->arr;

    bool changed = false;

    for (int i = 0; i < val_set->size; i++) {
        changed = changed || insert_val_set(a, arr[i]);
    }

    return changed;
}

// TODO: assumes all bases are grouped together
/* Returns whether a pt set is widened to ALL_MEM. */
bool widen_pt_set(PointToSet *a, AliasState *state) {
    Array *pt_set = (Array *) a->pt_set;
    MemStateObj **arr = (MemStateObj **) pt_set->arr;

    Var *prev_base = NULL;
    uint8_t bases = 0;
    for (int i = 0; i < pt_set->size; i++) {
        if (prev_base != arr[i]) {
            bases++;
            prev_base = arr[i];

            /* Widen pt_set to ALL_MEM. */
            if (bases > MEM_K_THRES) {
                free_array(pt_set);
                a->pt_set = (void *) get_all_mem(state);
                return true;
            }
        }
    }
    return false;
}

bool meet_pt_set(MemStateObj *a, MemStateObj *b, AliasState *state) {
    PTType a_type = a->pt_set.pt_type;
    PTType b_type = b->pt_set.pt_type;
    void *a_pt = a->pt_set.pt_set;
    void *b_pt = b->pt_set.pt_set;

    bool changed = false;

    if (b_type == NO_MEM) { return false; }

    switch (a_type) {
        case NO_MEM:
            changed = true;
            a->pt_set.pt_type = b_type;
            if (b_type == MAY_MEM) {
                a->pt_set.pt_set = array(sizeof(MemStateObj *), i); // TODO - fixed array
                union_pt_set(&a->pt_set, &b->pt_set);
            }
            else a->pt_set.pt_set = b_pt;
            break;
        case MUST_MEM:
            switch (b_type) {
                case MUST_MEM:
                    if (a_pt == b_pt) break;
                    /* If pt(a) MUST= x and pt(b) MUST= y, 
                     * pt(a) MAY= {x, y} after meet. */
                    changed = true;
                    a->pt_set.pt_type = MAY_MEM;
                    a->pt_set.pt_set = array(sizeof(MemStateObj *), i); // TODO - fixed array
                    insert_pt_set(&a->pt_set, a_pt);
                    insert_pt_set(&a->pt_set, b_pt);
                    break;
                case MAY_MEM:
                    changed = true;
                    a->pt_set.pt_type = MAY_MEM;
                    a->pt_set.pt_set = array(sizeof(MemStateObj *), i); // TODO - fixed array
                    insert_pt_set(&a->pt_set, a_pt);
                    union_pt_set(&a->pt_set, &b->pt_set);
                    if (widen_pt_set(&a->pt_set, state))
                        a->pt_set.pt_type = MAY_ALL_MEM;
                    break;
                case MAY_ALL_MEM:
                    changed = true;
                    a->pt_set.pt_type = MAY_ALL_MEM;
                    a->pt_set.pt_set = get_all_mem(state);
                    break;
                default:
            }
            break;
        case MAY_MEM:
            switch (b_type) {
                case MUST_MEM:
                    changed = insert_pt_set(&a->pt_set, b_pt);
                    if (changed && widen_pt_set(&a->pt_set, state))
                        a->pt_set.pt_type = MAY_ALL_MEM;
                    break;
                case MAY_MEM:
                    changed = union_pt_set(&a->pt_set, &b->pt_set);
                    if (changed && widen_pt_set(&a->pt_set, state))
                        a->pt_set.pt_type = MAY_ALL_MEM;
                    break;
                case MAY_ALL_MEM:
                    changed = true;
                    a->pt_set.pt_type = MAY_ALL_MEM;
                    a->pt_set.pt_set = get_all_mem(state);
                    break;
                default:
            }
            break;
        case MAY_ALL_MEM:
            break;
        default:
    }

    /* Update summary, i.e., if pt(a, b) is updated,
     * need to update the pt set of (a, ALL_VAL). */
    if (changed && a->mem.offset.type != ALL_VAL) {
        Val all; all.type = ALL_VAL;
        MemStateObj *summary = get_mem(a->mem.base, all, state);
        if (summary) meet_pt_set(summary, a, state);
    }

    return changed;
}

bool meet_val_set(MemStateObj *a, MemStateObj *b, AliasState *state) {
    ValType a_type = a->val_set.val_type;
    ValType b_type = b->val_set.val_type;
    void *a_vals = a->val_set.val_set;
    void *b_vals = b->val_set.val_set;

    bool changed = false;

    if (b_type == NO_VAL) { return false; }

    switch (a_type) {
        case NO_VAL:
            changed = true;
            a->val_set.val_type = b_type;
            a->val_set.val_set = array(sizeof(Val), i);  // TODO - fixed array, seed size 2
            union_val_set(&a->val_set, &b->val_set);
            break;
        case MUST_VAL:
            switch (b_type) {
                case MUST_VAL:
                    changed = union_val_set(&a->val_set, &b->val_set);
                    if (changed) a->val_set.val_type = MAY_VAL;
                    break;
                case MUST_NAI:
                    changed = true;
                    a->val_set.val_type = MAY_NAI;
                    union_val_set(&a->val_set, &b->val_set);
                    break;
                default:
                    changed = true;
                    a->val_set.val_type = b_type;
                    union_val_set(&a->val_set, &b->val_set);
            }
            break;
        case MUST_NAI:
            switch (b_type) {
                case MUST_VAL:
                    changed = true;
                    a->val_set.val_type = MAY_NAI;
                    union_val_set(&a->val_set, &b->val_set);
                    break;
                case MUST_NAI:
                    break;
                case MAY_VAL:
                    changed = true;
                    a->val_set.val_type = MAY_NAI;
                    union_val_set(&a->val_set, &b->val_set);
                    break;
                case MAY_NAI:
                    changed = true;
                    a->val_set.val_type = MAY_NAI;
                    union_val_set(&a->val_set, &b->val_set);
                    break;
                case MAY_ALL_VAL:
                    changed = true;
                    a->val_set.val_type = MAY_ALL_NAI;
                    union_val_set(&a->val_set, &b->val_set);
                    break;
                case MAY_ALL_NAI:
                    changed = true;
                    a->val_set.val_type = MAY_ALL_NAI;
                    union_val_set(&a->val_set, &b->val_set);
                    break;
                default:
            }
            break;
        case MAY_VAL:
            switch (b_type) {
                case MUST_VAL:
                    changed = true;
                    union_val_set(&a->val_set, &b->val_set);
                    break;
                case MUST_NAI:
                    changed = true;
                    a->val_set.val_type = MAY_NAI;
                    union_val_set(&a->val_set, &b->val_set);
                    break;
                case MAY_VAL:
                    changed = union_val_set(&a->val_set, &b->val_set);
                    break;
                default:
                    changed = true;
                    a->val_set.val_type = b_type;
                    union_val_set(&a->val_set, &b->val_set);
                    break;
            }
            break;
        case MAY_NAI:
            switch (b_type) {
                case MUST_VAL:
                    changed = true;
                    a->val_set.val_type = MAY_NAI;
                    union_val_set(&a->val_set, &b->val_set);
                    break;
                case MUST_NAI:
                    break;
                case MAY_VAL:
                    changed = true;
                    a->val_set.val_type = MAY_NAI;
                    union_val_set(&a->val_set, &b->val_set);
                    break;
                case MAY_NAI:
                    changed = union_val_set(&a->val_set, &b->val_set);
                    break;
                case MAY_ALL_VAL:
                    changed = true;
                    a->val_set.val_type = MAY_ALL_NAI;
                    union_val_set(&a->val_set, &b->val_set);
                    break;
                case MAY_ALL_NAI:
                    changed = true;
                    a->val_set.val_type = MAY_ALL_NAI;
                    union_val_set(&a->val_set, &b->val_set);
                    break;
                default:
            }
            break;
        case MAY_ALL_VAL:
            if (b_type == MUST_NAI || b_type == MAY_NAI || b_type == MAY_ALL_NAI) {
                changed = true;
                a->val_set.val_type = MAY_ALL_NAI;
                union_val_set(&a->val_set, &b->val_set);
            }
            break;
        case MAY_ALL_NAI:
            break;
        default:
    }

    /* Update summary, i.e., if val(a, b) is updated,
     * need to update the val set of (a, ALL_VAL). */
    if (changed && a->mem.offset.type != ALL_VAL) {
        Val all; all.type = ALL_VAL;
        MemStateObj *summary = get_mem(a->mem.base, all, state);
        if (summary) meet_val_set(summary, a, state);
    }

    return changed;
}

/* Transfer function for x = y: pt(x) = pt(x) meet pt(y). */
bool tf_copy(Inst *inst, AliasState *state) {
    bool changed = false;

    Operand lhs = inst->lhs;
    Operand rhs = inst->rhs;

    /* Get LHS's memory object. */
    Val offset; offset.type = VAL; offset.value = 0;
    MemStateObj *l = get_mem(lhs.var, offset, state);
    if (!l) {
        changed = true;
        l = create_mem(lhs.var, offset, state);
    }

    if (rhs.type == CONST) {
        /* Create a temp memory object. */
        MemStateObj t;
        t.pt_set.pt_type = MUST_MEM;
        t.pt_set.pt_set = get_err_mem(state);

        if (rhs.constant.type == INT) {
            t.val_set.val_type = MUST_VAL;
            t.val_set.val_set = array containing rhs.constant.value;
        }
        else {
            t.val_set.val_type = MUST_NAI;
            t.val_set.val_set = array containing NAI;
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
    Val offset; offset.type = VAL; offset.value = 0;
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
    t.pt_set.pt_set = array containing r;
    t.val_set.val_type = MUST_NAI;
    t.val_set.val_set = array containing NAI;

    changed = changed || meet_pt_set(l, &t, state);
    changed = changed || meet_val_set(l, &t, state);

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
    Val offset; offset.type = VAL; offset.value = 0;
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

    if (r->pt_set.pt_type == MUST_MEM || r->pt_set.pt_type == MAY_ALL_MEM) {
        MemStateObj *q = (MemStateObj *) r->pt_set.pt_set;
        changed = changed || meet_pt_set(l, q, state);
        changed = changed || val_pt_set(l, q, state);
    }
    else {
        Array *pt_set = (Array *) r->pt_set.pt_set;
        MemStateObj **arr = (MemStateObj **) pt_set->arr;

        for (int i = 0; i < pt_set->size; i++) {
            changed = changed || meet_pt_set(l, arr[i], state);
            changed = changed || val_pt_set(l, arr[i], state);
        }

        /* pt(LHS) cannot have a MUST relationship if
         * pt(RHS) has a MAY relationship. Same for Val(). */
        if (l->pt_set.pt_type == MUST_MEM) {
            changed = true;
            l->pt_set.pt_type = MAY_MEM;
        }
        if (l->val_set.val_type == MUST_VAL) {
            changed = true;
            l->val_set.val_type = MAY_VAL;
        }
        if (l->val_set.val_type == MAY_NAI) {
            changed = true;
            l->val_set.val_type = MAY_NAI;
        }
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
    Val offset; offset.type = VAL; offset.value = 0;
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

    if (l->pt_set.pt_type == MUST_MEM) {
        MemStateObj *q = (MemStateObj *) l->pt_set.obj;
        changed = changed || meet_pt_set(q, r, state);
        changed = changed || val_pt_set(q, r, state);
    }
    /* If pt(x) = ALL_MEM, pt(q) = pt(q) meet MAY pt(y) for
     * all mem state objs q. Same for val(q). */
    else if (l->pt_set.pt_type == MAY_ALL_MEM) {
        for (all mem state objs q in arena) {
            changed = changed || _tf_lhs_deref_helper(q, r, state);
        }
    }
    else {
        Array *pt_set = &l->pt_set.objs;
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
            changed = changed || _tf_lhs_deref_helper(arr[i], r, state);
        }
        /* Process marked mem state objs. */
        Array *map = (Array *) state->map.arr;
        for (int i = 0; i < base_count; i++) {
            Array *base_array = &map[bases[i]->ind];
            MemStateObj **base_objs = (MemStateObj **) base_array->arr;
            for (int j = 0; j < base_array->size; j++) {
                changed = changed || _tf_lhs_deref_helper(base_objs[j], r, state);
            }
        }
    }

    return changed;
}

/* Assumes a is a mem and b is an offset. */
PointToSet _op_mem(PointToSet a, ValSet b, Op op, bool *changed, AliasState *state) {
    PointToSet ret;

    if (a.pt_type == NO_MEM || b.val_type == NO_VAL) {
        ret.pt_type = NO_MEM;
        ret.pt_set = NULL;
    }
    else if (
        (a.pt_type == MUST_MEM && contains err) || b.val_type == MUST_NAI
    ) {
        ret.pt_type = MUST_MEM;
        ret.pt_set = array with err;
    }
    else if (a.pt_type == MAY_ALL_MEM) {
        ret.pt_type = MAY_ALL_MEM;
        ret.pt_set = a.pt_set;
        return ret;
    }
    else if (a.pt_type == MUST_MEM) {
        MemStateObj *obj = first obj from a.pt_set;

        if (b.val_type == MUST_VAL) {
            ret.pt_type = MUST_MEM;

            Val offset = obj->mem.offset op first val from b.val_set;
            MemStateObj *new = get_mem(obj->mem.base, offset, state);
            if (!new) {
                *changed = true;
                new = create_mem(obj->mem.base, offset, state);
            }

            ret.pt_set = array with new;
        }
        else {
            ret.pt_type = MAY_MEM;
            ret.pt_set = array(sizeof(MemStateObj *), i);

            Array *val_set = b.val_set;
            Val *arr = (Val *) val_set->arr;
            for (int i = 0; i < val_set->size; i++) {
                if (arr[i].type == NAI) {
                    MemStateObj *err = get_err_mem(state);
                    insert_pt_set(&ret, err);
                }
                else if (arr[i].type == ALL_VAL) {
                    Val offset = arr[i];
                    MemStateObj *new = get_mem(obj->mem.base, offset, state);
                    if (!new) {
                        *changed = true;
                        new = create_mem(obj->mem.base, offset, state);
                    }
                    insert_pt_set(&ret, new);
                }
                else if (arr[i].type == VAL) {
                    Val offset = obj->mem.offset op arr[i];
                    MemStateObj *new = get_mem(obj->mem.base, offset, state);
                    if (!new) {
                        *changed = true;
                        new = create_mem(obj->mem.base, offset, state);
                    }
                    insert_pt_set(&ret, new);
                }
            }
        }
    }
    else {
        ret.pt_type = MAY_MEM;
        ret.pt_set = array(sizeof(MemStateObj *), i);

        Array *pt_set = a.pt_set;
        MemStateObj **mem_arr = (MemStateObj **) pt_set->arr;

        Array *val_set = b.val_set;
        Val *val_arr = (Val *) val_set->arr;

        if (err in mem_arr || NAI in val_arr) {
            MemStateObj *err = get_err_mem(state);
            insert_pt_set(&ret, err);
        }

        for (obj in mem_arr other than err) {
            for (val in val_arr other than NAI) {
                Val offset = obj->mem.offset op val;
                MemStateObj *new = get_mem(obj->mem.base, offset, state);
                if (!new) {
                    *changed = true;
                    new = create_mem(obj->mem.base, offset, state);
                }
                insert_pt_set(&ret, new);
            }
        }
    }
    return ret;
}

ValSet _op_val(ValSet a, ValSet b, Op op) {
    if (a.val_type == NO_VAL || b.val_type == NO_VAL) return a;
    else if (a.val_type == MUST_NAI) return a;
    else if (b.val_type == MUST_NAI) return b;
    else if (a.val_type == MAY_ALL_NAI) return a;
    else if (b.val_type == MAY_ALL_NAI) return b;

    ValSet v;

    if (a.val_type == MUST_VAL) {
        v.val_type = b.val_type;
        if (NAI in b vals) add NAI to v.val_set;
        if (ALL_VAL in b vals) add ALL_VAL to v.val_set;
        for (val other than NAI and ALL_VAL in b vals) {
            insert_val_set(&v, a_val op val);
        }
        return v;
    }
    else if (a_val or b_val = NAI && a_val or b_val == ALL_VAL) {
        v.val_type = MAY_ALL_NAI;
        v.val_set = array with NAI and ALL_VAL;
        return v;
    } 
    else if (a_val or b_val == ALL_VAL) {
        v.val_type = MAY_ALL_VAL;
        v.val_set = array with ALL_VAL;
        return v;
    }
    else if (a_val or b_val = NAI) {
        v.val_type = MAY_NAI;
        v.val_set = array with NAI;
    }

    for (a_val in a vals other than NAI, ALL_VAL) {
        for (b_val in b vals other than NAI, ALL_VAL) {
            insert_val_set(&v, a_val op b_val);
        }
    }
    return v;
}

/* Transfer function for x = y op z:
 * Needs to handle the case where y has mem type and
 * z has int type, y has int type and z has mem type,
 * and both are int types. Note that since y, z represent
 * operands, y or z must have mem type, or both have
 * non-mem types. */
// TODO: be careful with temp array creation.
bool tf_arith(Inst *inst, AliasState *state) {
    bool changed = false;

    Operand lhs = inst->lhs;
    Operand rhs1 = inst->rhs1;
    Operand rhs2 = inst->rhs2;

    /* Get LHS's memory object. */
    Val offset; offset.type = VAL; offset.value = 0;
    MemStateObj *l = get_mem(lhs.var, offset, state);
    if (!l) {
        changed = true;
        l = create_mem(lhs.var, offset, state);
    }

    MemStateObj t;

    /* If both rhs operands are constants... */
    if (rhs1.type == CONST && rhs2.type == CONST) {
        t.pt_set.pt_type = MUST_MEM;
        t.pt_set.pt_set = get_err_mem(state);

        if (rhs1.constant.type == INT && rhs2.constant.type == INT) {
            t.val_set.val_type = MUST_VAL;
            t.val_set.val_set = array containing rhs1.constant.value + rh2.constant.value;
        }
        else {
            t.val_set.val_type = MUST_NAI;
            t.val_set.val_set = array containing NAI;
        }
    }
    /* If either rhs operand is a constant... */
    else if (rhs1.type == CONST || rhs2.type == CONST) {
        Operand c = rhs1.type == CONST ? rhs1 : rhs2;
        Operand v = rhs1.type == CONST ? rhs2 : rhs1;

        /* If the other rhs operand is an int variable... */
        if (v.var->type == INT) {
            t.pt_set.pt_type = MUST_MEM;
            t.pt_set.pt_set = get_err_mem(state);

            if (c.constant.type == INT) {
                t.val_set.val_type = MUST_VAL;
                t.val_set.val_set = array containing c.constant.value + v.var.value;
            }
            else {
                t.val_set.val_type = MUST_NAI;
                t.val_set.val_set = array containing NAI;
            }
        }
        /* If the other rhs operand is a mem variable... */
        else if (v.var->type == MEM) {
            ValSet val_set;

            if (rhs1.constant.type != INT) {
                val_set.val_type = MUST_NAI;
                val_set.val_set = array with err;
            }
            else {
                val_set.val_type = MUST_VAL;
                val_set.val_set = array with c.constant.value;
            }

            MemStateObj *r = get_mem(v.var, offset, state);
            if (!r) {
                changed = true;
                r = create_mem(v.var, offset, state);
            }

            t.pt_set = _op_mem(r->pt_set, val_set, op, &changed, state);
            t.val_set = _op_val(r->val_set, val_set, op);
        }
        /* Otherwise, error. */
        else {
            t.pt_set.pt_type = MUST_MEM;
            t.pt_set.pt_set = get_err_mem(state);
            t.val_set.val_type = MUST_NAI;
            t.val_set.val_set = array with NAI;
        }
    }
    /* Else if both rhs vars are variables... */
    else {
        /* If both have int type... */
        if (rhs1.var->type == INT && rhs2.var->type == INT) {
            t.pt_set.pt_type = MUST_MEM;
            t.pt_set.pt_set = get_err_mem(state);

            MemStateObj *r1 = get_mem(rhs1.var, offset, state);
            if (!r1) {
                changed = true;
                r1 = create_mem(rhs1.var, offset, state);
            }

            MemStateObj *r2 = get_mem(rhs2.var, offset, state);
            if (!r2) {
                changed = true;
                r2 = create_mem(rhs2.var, offset, state);
            }

            t.val_set = _op_val(r1->val_set, r2->val_set, op);
        }
        /* If one has int type... */
        else if (rhs1.var->type == INT || rhs2.var->type == INT) {
            Operand v = rhs1.var->type == INT ? rhs1 : rhs2;
            Operand m = rhs1.var->type == INT ? rhs2 : rhs1;

            MemStateObj *v_obj = get_mem(v.var, offset, state);
            if (!v_obj) {
                changed = true;
                v_obj = create_mem(v.var, offset, state);
            }

            MemStateObj *m_obj = get_mem(m.var, offset, state);
            if (!m_obj) {
                changed = true;
                m_obj = create_mem(m.var, offset, state);
            }

            t.pt_set = _op_mem(m_obj->pt_set, v_obj->val_set, op, &changed, state);
            t.val_set = _op_val(m_obj->val_set, v_obj->val_set, op);
        }
        /* Otherwise, error. */
        else {
            t.pt_set.pt_type = MUST_MEM;
            t.pt_set.pt_set = get_err_mem(state);
            t.val_set.val_type = MUST_NAI;
            t.val_set.val_set = array with NAI;
        }
    }

    changed = changed || meet_pt_set(l, &t, state);
    changed = changed || meet_val_set(l, &t, state);

    return changed;
}

/* TODO: for each tf, set pointer from operand to
 * corresponding mem object. needed for live mem analysis. */
bool tf(void *b, void *s) {
    Block *block = (Block *) b;
    AliasState *state = (AliasState *) s;

    bool changed = false;

    for (inst in block->insts) {
        switch (inst->type) {
            case INST_COPY:
                changed = changed || tf_copy(inst, state);
                break;
            case INST_ADDR:
                changed = changed || tf_addr(inst, state);
                break;
            case INST_RHS_DEREF:
                changed = changed || tf_rhs_deref(inst, state);
                break;
            case INST_LHS_DEREF:
                changed = changed || tf_lhs_deref(inst, state);
                break;
            case INST_ARITH:
                changed = changed || tf_arith(inst, state);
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
