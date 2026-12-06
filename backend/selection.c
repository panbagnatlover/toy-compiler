/* Instruction selection.
 * Each vreg in instruction is a flat struct, not pointer
 * because vreg is flow sensitive.
 * 
 * Treat x = &a as  LD r, a. a represents a stack location
 * and it is not known yet. Eventually will be ADD r, SP, #some_offset.
 * Treat x = *a as LD r1, [a]; LD r2, [r1].
 * [a], [r] both represent VMems.
 * [a] has pt set {a}, and [r] has pt set pt(a).
 * Treat x = a as LD r, [a].
 * 
 * By construction, two mems can only alias if they share
 * the same base location, or if they point to the same
 * base location. E.g., LDR r, [a, #1] and LDR r, [a, #2]
 * can overstep on each other depending on the size of
 * the moved object. If r1, r2 represent vregs, and
 * pt(r1) = {(a, #1)} and pt(r2) = {(a, #2)}, then
 * LDR r, [r1] and LDR r, [r2] can also overstep on
 * each other. */

#include "arena.h"
#include "block.h"
#include "memory.h"
#include "vmem.h"
#include "inst.h"
#include "dll.h"
#include "bitarray.h"
#include "reachingdef.h"
#include "rule.h"
#include "dominator.h"
#include "aliasmap.h"
#include "selection.h"
#include "instprofile.h"

typedef struct {
    bool added;
    bool removed;
    uint8_t process_count;
    Chain *chains[MAX_OPERAND];
    PointToSet pt_set;  // Only relevant if vmem base type is VMEM_BASE_VREG
} InstInfo;

typedef struct {
    Arena lowered_blocks;
    Array blocks;          // fixed block size
    Arena lowered_insts;   // fixed 
    Arena chain_arena;
    Arena uses;
    Arena defs;
    Array inst_info_arr;
    Array mem_chain_arr;   // block -> DLL mem chain
} SelectionContext;

SelectionContext *init_selection_context(Array *blocks) {
    SelectionContext *c = malloc(sizeof(SelectionContext));
    init_arena(sizeof(Block), DEFAULT_BUCKET_SIZE, &c->lowered_blocks);
    init_array(sizeof(Block *), blocks->size, &c->blocks);
    init_arena(sizeof(Inst), DEFAULT_BUCKET_SIZE, &c->lowered_insts);
    init_arena(sizeof(Chain), DEFAULT_BUCKET_SIZE, &c->chain_arena);
    init_arena(sizeof(Use), DEFAULT_ARRAY_SIZE, &c->uses);
    init_arena(sizeof(Def), DEFAULT_BUCKET_SIZE, &c->defs);
    /* We deliberately do not initialize inst info array until
     * insts are lowered. */
    return c;
}

/* Create use-def linkage between def inst and use inst,
 * assuming such a linkage does not exist yet. Each
 * vreg has its own def or use chain depending on whether
 * it is the lhs or rhs of an instruction. For a def vreg,
 * for each vregs that use it, there exists a separate
 * def-use linkage, where the defs are linked by a DLL.
 * For a use vreg, for each vregs that may define it, there
 * exists a separate use-def linkage, where the uses are
 * linked by a DLL.
 * Example diagram for the use-def chain, where an vreg is used
 * in two places, and for each instance, the vreg can be
 * defined by the same two definitions:
 *      D1                   D2
 *      |                     |
 *      def <-> def  def <-> def
 *      |          X          |
 *      use <-> use  use <-> use
 *      |                     |
 *      U1                    U2
 */
void create_use_def_chain(
    Inst *def_inst,
    uint8_t lhs_ind,
    Inst *use_inst,
    uint8_t rhs_ind,
    SelectionContext *sc
) {
    /* Get def and use chains. */
    InstInfo *def_info = sc->inst_info_arr[def_inst->ind];
    InstInfo *use_info = sc->inst_info_arr[use_inst->ind];
    Chain *d = def_info->chains[lhs_ind];
    Chain *u = use_info->chains[rhs_ind];

    /* If def or use chains do not exist, create them. */
    if (!d) {
        d = newchain(); // TODO create new chain on arena;
        d->type = CHAIN_DEF;
        d->owner = &def_inst->vregs[lhs_ind];
        def_info->chains[lhs_ind] = d;
    }
    if (!u) {
        u = newchain();
        u->type = CHAIN_USE;
        u->owner = &use_inst->vregs[rhs_ind];
        use_info->chains[rhs_ind] = u;
    }

    /* Create Def and Use objects. */
    Def *def = newdef();  // TODO create on arena;
    Use *use = newuse();  // TODO create on arena;

    def->use = use;
    def->chain = d;
    push_dll_elem(def, d);

    use->def = def;
    use->chain = u;
    push_dll_elem(use, u);
}

/* Returns a new array. Old blocks and instructions
 * will be freed. */
void selection(Array *blocks, Context *c) {
    /* Initialize selection context. */
    SelectionContext *sc = init_selection_context(blocks);

    Block **arr = (Block **) sc->blocks.arr;
    Block **old_arr = (Block **) blocks->arr;

    /* Create new block objects in arena and populate
     * pointer array in reverse postorder. */
    for (int i = 0; i < blocks->size; i++) {
        Block b;
        b.type = old_arr[i]->type;
        b.ind = i;
        b.rpo_num = i;
        ArenaRef ref = push_arena(&b, sizeof(Block), &sc->lowered_blocks);
        arr[i] = ref.ref;
    }

    // TODO: add APIs to use array as a stack / queue
    // TODO: size should be at least INST_POOL_SIZE
    Array worklist;
    init_array(sizeof(Inst *), DEFAULT_ARRAY_SIZE, &worklist);

    for (int i = 0; i < blocks->size; i++) {
        /* Create linkage between blocks. */
        Block *block = old_arr[i];
        arr[i]->bl0 = block->bl0 ? arr[block->bl0->rpo_num] : NULL;
        arr[i]->bl1 = block->bl1 ? arr[block->bl1->rpo_num] : NULL;
        for (p in block->prececessors) {
            arr[block->rpo_num]->predecessors.add(arr[p->rpo_num]);
        }

        if (block->type == ENTRY || block->type == EXIT) {
            continue;
        }

        DLL *old_insts = &(block->insts);
        arr[i]->insts = (DLL){ NULL, NULL, 0 };
        DLL *insts = &(arr[i]->insts);

        /* For each instruction in block,
         * lower it to machine instructions, set up
         * linkage, and add the machine instructions
         * to worklist. */
        Inst *old_inst = (Inst *) old_insts->head;
        while (old_inst) {
            DLL *new_insts = lower(old_inst);
            push_dll(new_insts, insts);
            old_inst = old_inst->next;
        }
        Inst *inst = (Inst *) insts->head;
        while (inst) {
            inst->block = arr[i];
            push_array(&inst, &worklist);
            inst = inst->next;
        }
    }

    /* Free stale arena and array objects in context. */
    free(c->block_arena); // TODO - free arena
    free(c->block_rpo_array.arr);
    free(c->inst_arena);  // TODO - free arena

    /* Create inst info objects for each lowered inst
     * and populate mem_chain_arr. */
    init_array(sizeof(InstInfo), sc->lowered_insts.total_occupied, &sc->inst_info_arr);
    init_array(sizeof(DLL), sc->blocks.size, &sc->mem_chain_arr);
    for (each new block) {
        DLL *mem_chain = sc->mem_chain_arr[block->rpo_num];

        for (each lowered inst) {
            /* Initialize inst info. */
            InstInfo info;
            info.added = false;
            info.removed = false;
            info.process_count = 0;
            for (uint8_t i = 0; i < MAX_OPERAND; i++) {
                info.chains[i] = NULL;
            }
            push_array(&info, &sc->inst_info_arr);

            /* If instruction has vmem, populate mem_chain_arr. */
            if (lowered inst->has_vmem) push_dll_elem(&lowered_inst, mem_chain);
        }
    }

    /* Analyze reaching definitions on vregs. */
    ReachingDefContext *rd = reaching_def(sc->blocks);
    Array *dfa_objs_arr = rd->objs;
    Array *dfa_defs_arr = rd->defs;
    ReachingDefDFAObject *dfa_objs = (ReachingDefDFAObject *) dfa_objs_arr->arr;
    BitArray **dfa_defs = (BitArray **) dfa_defs_arr->arr;

    /* TODO: tag def / use for each block. */
    /* Build use-def chain for each vreg. */
    for (int i = 0; i < dfa_objs_arr->size; i++) {
        Block *block = dfa_objs[i].block;
        BitArray *reaching_defs = dfa_objs[i].in;
        Inst *inst = (Inst *) block->insts.head;
        for (each inst) {
            BitArray tmp = bitarray();
            /* For each used vreg, find the set of reached definitions
             * and set up use-def chains. */
            for (each used vreg) {
                size_t iter = 0;
                intersect_bitarray(dfa_defs[vreg->var->ind], reaching_defs, &tmp);
                while(iter = iter_bitarray(tmp, iter)) {
                    Inst *def_inst = get inst with ind iter from sc->lowered_insts;
                    create_use_def_chain(def_inst, 0, inst, vreg.ind, sc);
                    iter++;
                }
            }
            reaching_defs = gen U (reaching_defs - kill);
        }
    }

    /* Create a temp changed array for logging insts
     * that are modified in each iteration. */
    Array changed;
    init_array(sizeof(Inst *), DEFAULT_ARRAY_SIZE, &changed);

    while (worklist.size) {
        Inst *inst = back_array(worklist);
        pop_array(&worklist);

        InstInfo *inst_info = sc->inst_info_arr[inst->ind];
        inst_info->added = false;
        if (inst_info->removed) continue;

        /* Cap process count by MAX_PROCESS_COUNT to
         * avoid infinite recursion. */
        inst_info->process_count++;

        Array *rules = get_all_rules(inst);
        for (rule_ind in rules) {
            Rule *rule = get_rule(rule_ind);
            if (!rule->check_eligibility(inst)) continue;
            rule->combine(inst, &changed, inst_info);
            for (changed_inst in changed) {
                InstInfo *changed_info = sc->inst_info_arr[changed_inst->ind];
                if (!changed_info->added) {
                    push_array(&changed_inst, &worklist);
                    changed_info->added = true;
                }
            }
            reset_array(&changed);
            break;
        }
    }

    /* Add the new blocks and insts to Context. */
    c->block_arena = sc->lowered_blocks;
    c->block_rpo_array = sc->blocks;
    c->inst_arena = sc->lowered_insts;

    // /* TODO after function implementation
    //  * - Add prologue and epilogue */
    // MBlock *m_entry = map[b_entry];
    // MBlock *m_exit = map[b_exit];

    // /* TODO - create new blocks */
    // next ins = SUB SP, SP, #8;
    // next ins = STR FP, [SP];
    // next ins = MOV FP, SP;
    // next ins = SUB SP, SP, size;  // size TBD

	// // TODO - after register alloc, save callee-managed register state

    // // TODO - tear down, restore callee-managed register state
    // m_exit->head = MOV SP, FP;
    // next ins = LDR FP, [SP];
    // next ins = ADD SP, SP, #8;
    // next ins = br [SP];
    
    // create next block;
    // next ins = ADD SP, SP #8;
}

/* Macro expansion. */
/* TODO: pass down alias info. See brain dump after this.
 * TODO: keep LDR, STR simple, with bool signed and
 * uint8_t width. Adjust LDR and STR instructions
 * during final emission. */
Inst *lower(Inst *instruction) {
    switch (instruction->type) {

        case COPY:
            VReg r = newvreg();
            Inst *head;
            MINst *tail;
            if (lhs is register) copy lhs attributes to r;

            if (rhs is constant integer) {
                Int i = newint(rhs.value);
                r.type = REG_X;
                head = MOV r, i;
            }
            else if (rhs is constant fp) {
                Fp c = newfp(rhs.value);  // Creates a fp in constant pool, which will be keyed by a labeled location
                r.type = REG_V;
                head = LDR r, c;  // LDR r, =label
            }
            else if (rhs is register) {
                VReg r2 = newvreg();
                copy rhs attributes to r2;
                r.type = rhs.type;
                head = MOV r, r2;
            }
            else {
                Loc l = newloc();
                copy rhs attributes to l;
                r.type = l.type;
                head = LDR r, l;  // LDR r, [SP, offset]
            }

            if (lhs is register) tail = head;
            else {
                Loc l = newloc();
                copy lhs attributes to l;
                tail = STR r, l;  // STR r, [SP, offset]
                head->next = tail;
                tail->prev = head;
            }

            return head;

        case ...:
            ...

        case a[i] = b:
            if a, i, b are vreg:
                STR b, [a, i];
                // Set a[i] alias
            else if a is stack, i, b are vreg:
                LDR r, a;
                STR b, [r, i];
                // Set r[i] alias
            else if ...

        case a = b[i]:
            if a, b, i are vreg:
                LDR a, [b, i];
            else if a is stack, b, i are vreg:
                LDR r, [b, i];
                STR r, a;
            else if ...

        case a = &b:
            if a is vreg:
                ADR a, b;  // Marking a = b.loc
            else if...

        case COND:
            ...
            return;

        default:
            /* TODO - raise error */
    }
}

bool interval_overlap(int offset_a, int size_a, int offset_b, int size_b) {
    int l_offset, r_offset;
    int l_size, r_size;
    if (offset_a <= offset_b) {
        l_offset = offset_a;
        r_offset = offset_b;
        l_size = size_a;
        r_size = size_b;
    }
    else {
        l_offset = offset_b;
        r_offset = offset_a;
        l_size = size_b;
        r_size = size_a;
    }
    return l_offset + l_size > r_offset && l_offset < r_offset + r_size;
}

/* Given two VMems, return MUST_ALIAS, MAY_ALIAS,
 * or NO_ALIAS. */
// TODO - during lowering, populate pt sets.
AliasType alias(VMem *a, VMem *b, SelectionContext *sc) {
    Array *info_arr = &sc->inst_info_arr;
    InstInfo *arr = (InstInfo *) info_arr->arr;
    PointToSet *a_pt = &arr[a->inst->ind].pt_set;
    PointToSet *b_pt = &arr[b->inst->ind].pt_set;

    /* If either a or b have NO MEM, raise error. */
    if (a_pt->pt_type == NO_MEM || b_pt->pt_type == NO_MEM)
        raise error;
    /* If either a or b MUST point to ERR, return NO ALIAS. */
    if (a_pt->pt_type == MUST_MEM && a_pt->err) return NO_ALIAS;
    if (b_pt->pt_type == MUST_MEM && b_pt->err) return NO_ALIAS;
    /* If either a or b MAY point to ALL_MEM, return MAY_ALIAS. */
    if (a_pt->pt_type == MAY_ALL_MEM || b_pt->pt_type == MAY_ALL_MEM)
        return MAY_ALIAS;
    /* If both MUST point to some memory... */
    if (a_pt->pt_type == MUST_MEM && b_pt->pt_type == MUST_MEM) {
        MemStateObj *a_obj = a_pt->mems.obj;
        MemStateObj *b_obj = b_pt->mems.obj;
        /* If pointed-to memories do not share base, return NO ALIAS. */
        if (a_obj->mem.base != b_obj->mem.base) return NO_ALIAS;
        /* If pointed-to memories share base and intervals overlap,
         * return MUST_ALIAS. Else, NO_ALIAS. */
        if (interval_overlap(a_obj->mem.offset.value, a->size, b_obj->mem.offset.value, b->size))
            return MUST_ALIAS;
        /* Else, no alias. Note that MAY relationship cannot
         * have ALL_VAL offset. */
        return NO_ALIAS;
    }
    /* If either MAY point to some memory... */
    else {
        if (a_pt->pt_type == MUST_MEM || b_pt->pt_type == MUST_MEM) {
            MemStateObj *must_obj;
            SArray *may_objs;
            uint8_t l_size, r_size;
            if (a_pt->pt_type == MUST_MEM) {
                must_obj = a_pt->mems.obj;
                may_objs = &b_pt->mems.objs;
                l_size = a->size;
                r_size = b->size;
            }
            else {
                must_obj = b_pt->mems.obj;
                may_objs = &a_pt->mems.objs;
                l_size = b->size;
                r_size = a->size;
            }

            MemStateObj **arr = (MemStateObj **) may_objs->arr;
            uint8_t i = find_insertion_pt_sarray(must_obj, may_objs);
            /* Compare objs around insertion point. */
            for (uint8_t j = i; j < i + 2 && j < may_objs->size; j++) {
                if (arr[i]->mem.base == must_obj->mem.base) {
                    if (arr[i]->mem.offset.type == ALL_VAL) return MAY_ALIAS;
                    if (
                        interval_overlap(
                            must_obj->mem.offset.value, l_size,
                            arr[i]->mem.offset.value, r_size
                        )
                    ) return MAY_ALIAS;
                }
            }
            return NO_ALIAS;
        }

        /* Otherwise, if both MAY point to some memory... */
        SArray *a_objs = &a_pt->mems.objs;
        SArray *b_objs = &b_pt->mems.objs;
        if (!a_objs->size || !b_objs->size) return NO_ALIAS;

        MemStateObj **a_arr = (MemStateObj **) a_objs->arr;
        MemStateObj **b_arr = (MemStateObj **) b_objs->arr;
        uint8_t i = 0;
        uint8_t j = 0;

        while (i < a_objs->size || j < b_objs->size) {
            Var *a_var = a_arr[i]->mem.base;
            Var *b_var = b_arr[j]->mem.base;
            Val a_offset = a_arr[i]->mem.offset;
            Val b_offset = a_arr[i]->mem.offset;
            /* Since both arrays are sorted, linearly compare
             * the base vars and skip pairs that don't have
             * matching bases. */
            if (a_var->ind < b_var->ind) { i++; continue; }
            if (a_var->ind > b_var->ind) { j++; continue; }
            /* If a pair of objs have the same base and either
             * has ALL_VAL offset, return MAY_ALIAS. */
            if (a_offset.type == ALL_VAL || b_offset.type == ALL_VAL) return MAY_ALIAS;
            /* Else if a pair of objs have the same base, compare
             * if offset intervals overlap. */
            if (
                interval_overlap(
                    a_offset.value, a->size,
                    b_offset.value, b->size
                )
            ) return MAY_ALIAS;
            /* Increment relevant index for the next comparison. */
            if (i == a_objs->size - 1) j++;
            else if (j == b_objs->size - 1) i++;
            else if (a_offset.value < b_offset.value) i++;
            else j++;
        }
    }
}
