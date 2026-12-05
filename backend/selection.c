/* Instruction selection.
 * Each vreg in instruction is a flat struct, not pointer
 * because vreg is flow sensitive.
 * TODO: instruction on an arena or array? Arena is difficult
 * for conversion from bitarray to inst.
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
    Array inst_info_arr;
} SelectionContext;

SelectionContext *init_selection_context(Array *blocks) {
    SelectionContext *c = malloc(sizeof(SelectionContext));
    init_arena(sizeof(Block), DEFAULT_BUCKET_SIZE, &c->lowered_blocks);
    init_array(sizeof(Block *), blocks->size, &c->blocks);
    init_arena(sizeof(Inst), DEFAULT_BUCKET_SIZE, &c->lowered_insts);
    init_arena(sizeof(Chain), DEFAULT_BUCKET_SIZE, &c->chain_arena);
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

    /* Create inst info objects for each lowered inst. */
    init_array(sizeof(InstInfo), sc->lowered_insts.total_occupied, &sc->inst_info_arr);
    for (each lowered inst in arena) {
        InstInfo info;
        info.added = false;
        info.removed = false;
        info.process_count = 0;
        for (uint8_t i = 0; i < MAX_OPERAND; i++) {
            info.chains[i] = NULL;
        }
        push_array(&info, &sc->inst_info_arr);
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

    /* TODO: build memory chain. */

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

        /* TODO: need to incrementally change block def and use? */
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
// TODO: if var type, compare var.location.
// if aloc type: if base is var, compare base and offset.
// if base is vreg, compare pt sets.
// no need to compare sloc type.
AliasType alias(VMem *a, VMem *b, SelectionContext *sc) {
    /* If VMem is represented by a global static variable,
     * directly compare the variable. */
    if (a->type == VMEM_VAR && b->type == VMEM_VAR) {
        return a->loc.global_var == b->loc.global_var ? MUST_ALIAS : NO_ALIAS;
    }

    /* If VMem is represented by a stack variable,
     * compare base and offset. */
    if (
        a->loc.aloc.base_type == VMEM_BASE_VAR
        && b->loc.aloc.base_type == VMEM_BASE_VAR
    ) {
        // TODO: directly compare.
    }

    /* If both VMems are represented by a vreg,
     * loop through the pt sets and assess overlap. */
    if (
        a->loc.aloc.base_type == VMEM_BASE_VREG
        && b->loc.aloc.base_type == VMEM_BASE_VREG
    ) {

    }

    /* If only one VMem is represented by a vreg,
     * loop through the pt set and assess overlap. */
    if (
        a->loc.aloc.base_type == VMEM_BASE_VREG
        && b->loc.aloc.base_type == VMEM_BASE_VREG
    ) {
        // TODO - assess both against global_var and stack var.
    }

    /* If either none, raise error. */
    /* If both must and share base, and overlap, MUST. */
    /* If either may, and share base, and overlap, MAY. */

    /* If either a or b have NO MEM, raise error. */
    if (a_pt.pt_type == NO_MEM || b_pt.pt_type == NO_MEM)
        raise error;
    /* If either a or b MUST point to ERR, return NO ALIAS. */
    if (a_pt.pt_type == MUST_MEM && err in a_pt) return NO_ALIAS;
    if (b_pt.pt_type == MUST_MEM && err in b_pt) return NO_ALIAS;
    /* If either a or b MAY point to ALL_MEM, return MAY_ALIAS. */
    if (a_pt.pt_type == MAY_ALL_MEM || b_pt.pt_type == MAY_ALL_MEM)
        return MAY_ALIAS;
    /* If both MUST point to some memory... */
    if (a_pt.pt_type == MUST_MEM && b_pt.pt_type == MUST_MEM) {
        MemStateObj *a_obj = get first obj from a_pt;
        MemStateObj *b_obj = get first obj from b_pt;
        /* If pointed-to memories do not share base, return NO ALIAS. */
        if (a_obj->mem.base != b_obj->mem.base) return NO_ALIAS;
        /* If pointed-to memories share base and intervals overlap,
         * return MUST_ALIAS. Else, NO_ALIAS. */
        if (interval_overlap(a_obj->mem.offset.value, size_a, b_obj->mem.offset.value, size_b))
            return MUST_ALIAS;
        return NO_ALIAS;
    }
    /* If either MAY point to some memory... */
    else {
        if (a_pt.pt_type == MUST_MEM || b_pt.pt_type == MUST_MEM) {
            MemStateObj *must_obj;
            Array *may_objs;
            int l_size, r_size;
            if (a_pt.pt_type == MUST_MEM) {
                must_obj = (MemStateObj *) a_pt.pt_set;
                may_objs = b_pt.pt_set;
                l_size = a->size;
                r_size = b->size;
            }
            else {
                must_obj = (MemStateObj *) b_pt.pt_set;
                may_objs = a_pt.pt_set;
                l_size = b->size;
                r_size = a->size;
            }
            for (obj in may_objs) {
                if (may_obj->mem.base != must_obj->mem.base) continue;
                if (may_obj->mem.offset.type == ALL_VAL) return MAY_ALIAS;
                if (
                    interval_overlap(
                        must_obj->mem.offset.value, l_size,
                        may_obj->mem.offset.value, r_size
                    )
                ) return MAY_ALIAS;
            }
            return NO_ALIAS;
        }
        
        Array *a_objs = a_pt.pt_set;
        Array *b_objs = b_pt.pt_set;

        for (a_obj in a_objs) {
            for (b_obj in b_objs) {
                if (a_obj->mem.base != b_obj->mem.base) continue;
                if (a_obj->mem.offset.type == ALL_VAL) return MAY_ALIAS;
                if (b_obj->mem.offset.type == ALL_VAL) return MAY_ALIAS;
                if (
                    interval_overlap(
                        a_obj->mem.offset.value, a->size,
                        b_obj->mem.offset.value, b->size
                    )
                ) return MAY_ALIAS;
            }
        }
        return NO_ALIAS;
    }
}


y = &a;
x1 = y + 1;
z1 = *x1;
x2 = y + 2;
z2 = *x2;


y = &a; // pt(y) = {a}
t = y + 1; // pt(t) = {a, 1};
*t = x; // val(a, 1) = val(x);
t2 = y + 2; // pt(t2) = {a, 2};
*t2 = z; // val(a, 2) = val(z);
k = &t; // pt(k) = {t};
t3 = y + 1; // pt(t3) = {a, 1};

x = 0x12345; // pt(x) = {0x12345}
*x = 1; // val(0x12345) = 1
ST [x], #0x12345; // Store to x.location, x represents (r1, r2), pt(mem) = {x}
LD r, [x];  // Load value at x.location
ST [r], #1;  // Store 1 to 0x12345

t = y + 1;
*t = x;
t2 = y + 2;
*t2 = z;
// If t, t2 are vregs
ADD t, y, 1;
ST [t], x; // Store to t.value; pt(mem) = pt(t) = {a, 1}
ADD t2, y, 2;
ST [t2], z; // Store to t2.value; pt(mem) = pt(t2) = {a, 2}
// If t, t2 are stack locs
ADD r, y, 1;
ST [<t>], r; // Store to t.loc; pt(mem) = t; mem.value = t.location
LD r2, [<t>];
ST [r2], x;  // Store to r2.value; pt(mem) = pt(t) = {a, 1}
ADD r3, y, 2;
ST [<t2>], r3; // Store to t2.loc; pt(mem) = t2
LD r4, [<t2>];
ST [r4], z;  // Store to r4.value; pt(mem) = pt(t2) = {a, 2}

ADD r1, y, 1;
ST r1, [mem1]; // pt(mem1) MUST= {(x, 0)}
LD r2, [mem1];
LD r3, [r2];  // pt(r2) = pt(x, 0)
