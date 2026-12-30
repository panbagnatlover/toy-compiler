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
        d->owner = &def_inst->mc.vregs[lhs_ind];
        def_info->chains[lhs_ind] = d;
    }
    if (!u) {
        u = newchain();
        u->type = CHAIN_USE;
        u->owner = &use_inst->mc.vregs[rhs_ind];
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
            DLL new_insts;
            lower(old_inst, &new_insts);
            push_dll(&new_insts, insts);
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
        if (inst_info->removed || inst_info->process_count >= MAX_PROCESS_COUNT) continue;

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
}

/* Macro expansion. */
/* TODO: pass down alias info. See brain dump after this.
 * TODO: keep LDR, STR simple, with bool signed and
 * uint8_t width. Adjust LDR and STR instructions
 * during final emission. */
/* 
    IR_COPY,        // a = b
    IR_NEG,         // a = -b
    IR_NOT,         // a = ~b
    IR_ADD,         // a = b + c
    IR_SUB,         // a = b - c
    IR_MUL,         // a = b * c
    IR_DIV,         // a = b / c
    IR_AND,         // a = b && c
    IR_OR,          // a = b || c
    IR_LDR,         // a = *b
    IR_ADDR,        // a = &b
    IR_STR,         // *a = b
    IR_ARR_STR,     // a[i] = b
    IR_ARR_LDR,     // b = a[i]
    IR_BR_LCMP,     // if a < b goto L1
    IR_BR_GCMP,     // if a > b goto L1
    IR_BR_LECMP,    // if a <= b goto L1
    IR_BR_GECMP,    // if a >= b goto L1
    IR_BR_EQCMP,    // if a == b goto L1
    IR_BR_NECMP,    // if a != b goto L1
    IR_BR_TRUE,     // if a goto L1
    IR_BR_FALSE,    // if ~a goto L1
    IR_BR,          // goto L1
 */

/* Create vmem from a stack variable during lowering.
 * The stack variable may be accompanies by an offset value. */
void _init_stack_var_vmem(
    VMem *vmem,
    Var *var,
    int cons_offset,
    Var *var_offset,
    Inst *inst,
    AliasState *state,
    SelectionContext *sc
) {
    Array *info_arr = &sc->inst_info_arr;
    InstInfo *info = &((InstInfo *) info_arr->arr)[inst->ind];

    vmem->inst = inst;
    vmem->size = var->type->width;
    vmem->type = VMEM_LOC;
    vmem->loc.base_type = VMEM_BASE_VAR;
    vmem->loc.var_base = var;

    /* Populate offset. */
    ValSet *val_set = NULL;
    if (var_offset) {
        vmem->loc.offset_type = VMEM_OFFSET_VAR;
        vmem->loc.var_offset = var_offset;
        /* Extract offset values. */
        Val tmp_o = { VAL, 0 };
        MemStateObj *obj = get_mem(var_offset, tmp_o, state);
        val_set = &obj->val_set;
    }
    else {
        vmem->loc.offset_type = VMEM_OFFSET_CONS;
        vmem->loc.cons_offset = cons_offset;
    }

    /* When a vmem consists of a stack variable, it points to
     * the stack variable itself. It is guaranteed that every
     * mem(base, offset) combo exists from alias analysis. */
    if (!val_set) {
        info->pt_set.pt_type = MUST_MEM;
        Val tmp_o = { VAL, cons_offset };
        info->pt_set.mems.obj = get_mem(var, tmp_o, state);
        info->pt_set.all = false;
        info->pt_set.err = false;
    }
    else if (val_set->val_type == NO_VAL || val_set->val_type == MUST_NAI) {
        raise error;
    }
    else if (val_set->val_type == MAY_ALL_VAL || val_set->val_type == MAY_ALL_NAI) {
        info->pt_set.pt_type = MAY_MEM;
        Val tmp_o = { ALL_VAL, 0 };
        MemStateObj *obj = get_mem(var, tmp_o, state);
        insert_sarray(obj, &info->pt_set.mems.objs);
        info->pt_set.all = false;
        info->pt_set.err = false;
    }
    else if (val_set->val_type == MUST_VAL) {
        info->pt_set.pt_type = MUST_MEM;
        Val tmp_o = { VAL, val_set->vals.val.value };
        info->pt_set.mems.obj = get_mem(var, tmp_o, state);
        info->pt_set.all = false;
        info->pt_set.err = false;
    }
    else {
        info->pt_set.pt_type = MAY_MEM;
        if (val_set->nai) info->pt_set.err = true;
        info->pt_set.all = false;
        for (uint8_t i = 0; i < VAL_K_THRES; i++) {
            Val tmp_o = { VAL, ((size_t *) val_set->vals.vals.arr)[i] };
            MemStateObj *obj = get_mem(var, tmp_o, state);
            insert_sarray(obj, &info->pt_set.mems.objs);
        }
    }
}

/* Create vmem from a global mem variable during lowering. */
void _init_global_var_vmem(
    VMem *vmem,
    Var *var,
    Inst *inst,
    AliasState *state,
    SelectionContext *sc
) {
    Array *info_arr = &sc->inst_info_arr;
    InstInfo *info = &((InstInfo *) info_arr->arr)[inst->ind];

    vmem->inst = inst;
    vmem->size = var->type->width;
    vmem->global_var = var;
    vmem->type = VMEM_VAR;

    /* When a vmem consists of a global variable, it points to
     * the global variable itself. */
    info->pt_set.pt_type = MUST_MEM;
    Val tmp_o = { VAL, 0 };
    info->pt_set.mems.obj = get_mem(var, tmp_o, state);
    info->pt_set.all = false;
    info->pt_set.err = false;
}

/* Create vmem from a reg variable during lowering.
 * The reg variable is created during lowering and
 * cannot be accompanied by an offset value. */
void _init_vreg_var_vmem(
    VMem *vmem,
    Var *var,
    Inst *inst,
    PointToSet *pt_set,
    SelectionContext *sc
) {
    Array *info_arr = &sc->inst_info_arr;
    InstInfo *info = &((InstInfo *) info_arr->arr)[inst->ind];

    vmem->inst = inst;
    vmem->size = var->type->width;
    vmem->loc.base_type = VMEM_BASE_VAR;
    vmem->loc.var_base = var;
    vmem->loc.offset_type = VMEM_OFFSET_CONS;
    vmem->loc.cons_offset = 0;
    vmem->type = VMEM_LOC;

    /* When a vmem consists of a reg variable, it inherits the
     * point-to set from IR. */
    info->pt_set.pt_type = pt_set->pt_type;
    info->pt_set.all = pt_set->all;
    info->pt_set.err = pt_set->err;
    if (pt_set->pt_type == MUST_MEM) info->pt_set.mems.obj = pt_set->mems.obj;
    else info->pt_set.mems.objs = pt_set->mems.objs;
}

/* Create MOV or FMOV instruction. */
void emit_mov(DLL *dll, Var *l, Operand *r) {
    /* Ensure left side is a virtual register. */
    if (l->var_type != VAR_REG) raise error;

    Inst *inst = newinst();
    inst->mc.has_vmem = false;
    inst->mc.vregs[0].ind = 0;
    inst->mc.vregs[0].inst = inst;
    inst->mc.vregs[0].var = l;

    /* If the right operand is a constant... */
    if (r->id == CONST) {
        switch (r->constant.type) {
            case T_INT:
                inst->type = INST_MOV;
                inst->mc.mov.imm = true;
                inst->mc.mov.int_c = r->constant.num;
                break;
            case T_BOOL:
                inst->type = INST_MOV;
                inst->mc.mov.imm = true;
                inst->mc.mov.int_c = (int) r->constant.boo;
                break;
            case T_FLOAT:
                inst->type = INST_FMOV;
                inst->mc.fmov.imm = true;
                inst->mc.fmov.fp_c = r->constant.flo;
                break;
            default:
                raise error;
        }
    }

    /* Else if right operand is a virtual register... */
    else if (r->var->var_type == VAR_REG) {
        inst->mc.vregs[1].ind = 1;
        inst->mc.vregs[1].inst = inst;
        inst->mc.vregs[1].var = r->var;

        switch (r->var->type->id) {
            case T_INT:
                inst->type = INST_MOV;
                inst->mc.mov.imm = false;
                break;
            case T_BOOL:
                inst->type = INST_MOV;
                inst->mc.mov.imm = false;
                break;
            case T_FLOAT:
                inst->type = INST_FMOV;
                inst->mc.fmov.imm = false;
                break;
            default:
                raise error;
        }
    }

    else raise error;

    push_dll_elem(inst, dll);
}

void emit_str(
    DLL *dll,
    Var *var,           /* Virtual register. */
    Var *base,          /* Base stack variable. */
    int cons_offset,    /* Populated if a vmem has constant offset. */
    Var *var_offset,    /* Populated if a vmem has variable offset. */
    AliasState *state,
    SelectionContext *sc
) {
    /* Ensure input var is a virtual register. */
    if (var->var_type != VAR_REG) raise error;

    Inst *inst = newinst();
    inst->type = INST_STR;
    inst->mc.has_vmem = true;
    inst->mc.vregs[0].ind = 0;
    inst->mc.vregs[0].inst = inst;
    inst->mc.vregs[0].var = var;

    /* If base var is a stack variable... */
    if (base->var_type == VAR_STACK)
        _init_stack_var_vmem(
            &inst->mc.str.vmem,
            base,
            cons_offset,
            var_offset,
            inst,
            state,
            sc
        );
    /* If base var is a global raw address... */
    else if (base->var_type == VAR_RAW_ADDR)
        _init_global_var_vmem(
            &inst->mc.str.vmem,
            base,
            inst,
            state,
            sc
        );
    /* Else, raise error. */
    else raise error;

    push_dll_elem(inst, dll);
}

void emit_ldr(
    DLL *dll,
    Var *var,           /* Virtual register. */
    Var *base,          /* Base stack variable. */
    int cons_offset,    /* Populated if a vmem has constant offset. */
    Var *var_offset,    /* Populated if a vmem has variable offset. */
    AliasState *state,
    SelectionContext *sc
) {
    /* Ensure input var is a virtual register. */
    if (var->var_type != VAR_REG) raise error;

    Inst *inst = newinst();
    inst->type = INST_LDR;
    inst->mc.has_vmem = true;
    inst->mc.vregs[0].ind = 0;
    inst->mc.vregs[0].inst = inst;
    inst->mc.vregs[0].var = var;

    /* If base var is a stack variable... */
    if (base->var_type == VAR_STACK)
        _init_stack_var_vmem(
            &inst->mc.ldr.vmem,
            base,
            cons_offset,
            var_offset,
            inst,
            state,
            sc
        );
    /* If base var is a global raw address... */
    else if (base->var_type == VAR_RAW_ADDR)
        _init_global_var_vmem(
            &inst->mc.ldr.vmem,
            base,
            inst,
            state,
            sc
        );
    /* Else, raise error. */
    else raise error;

    push_dll_elem(inst, dll);
}

/* Emit ADD or FADD instruction. Recall that type casting
 * is done in frontend, so all input variables are either
 * all ints or all floats. */
void emit_add(DLL *dll, Var *lhs, Var *rhs1, Var *rhs2) {
    Inst *inst = newinst();
    inst->mc.has_vmem = false;

    inst->mc.vregs[0].ind = 0;
    inst->mc.vregs[0].inst = inst;
    inst->mc.vregs[0].var = lhs;

    inst->mc.vregs[1].ind = 1;
    inst->mc.vregs[1].inst = inst;
    inst->mc.vregs[1].var = rhs1;

    inst->mc.vregs[2].ind = 2;
    inst->mc.vregs[2].inst = inst;
    inst->mc.vregs[2].var = rhs2;

    if (lhs->type->id == T_INT) inst->type = INST_ADD;
    else if (lhs->type->id == T_FLOAT) inst->type = INST_FADD;
    else raise error;

    push_dll_elem(inst, dll);
}

void lower_copy(
    Inst *inst,     /* IR instruction to lower. */
    DLL *dll,
    AliasState *state,
    SelectionContext *sc,
    Context *c
) {
    Var *lhs = inst->ir.copy.lhs.var;

    /* If right side is a constant or virtual register... */
    if (
        inst->ir.copy.rhs.id == CONST
        || inst->ir.copy.rhs.var->var_type == VAR_REG
    ) {
        /* If left side is a virtual register, emit MOV instruction. */
        if (lhs->var_type == VAR_REG) {
            emit_mov(dll, lhs, &inst->ir.copy.rhs);
        }
        /* If left side is a stack variable and right side is
         * a constant, emit STR instruction. */
        else if (inst->ir.copy.rhs.id == CONST) {
            Var *var = newvar(NULL, inst->ir.copy.rhs.constant.type, c);
            emit_mov(dll, var, &inst->ir.copy.rhs);
            emit_str(dll, var, lhs, 0, NULL, state, sc);
        }
        /* If left side is a stack variable and right side is
         * a virtual register, directly store the right side. */
        else {
            Var *rhs = inst->ir.copy.rhs.var;
            emit_str(dll, rhs, lhs, 0, NULL, state, sc);
        }
    }
    /* If right side is a stack variable... */
    else {
        Var *rhs = inst->ir.copy.rhs.var;

        /* If left side is a virtual register, directly load
         * from the right side location. */
        if (lhs->var_type == VAR_REG) {
            emit_ldr(dll, lhs, rhs, 0, NULL, state, sc);
        }
        /* If left side is a stack variable, load right side
         * into a temp variable, and emit STR. */
        else {
            Var *var = newvar(NULL, rhs->type, c);
            emit_ldr(dll, var, rhs, 0, NULL, state, sc);
            emit_str(dll, var, lhs, 0, NULL, state, sc);
        }
    }
}

void lower_add(
    Inst *inst,
    DLL *dll,
    AliasState *state,
    SelectionContext *sc,
    Context *c
) {
    /* If any rhs operand is a constant or stack variable,
     * load it to a register. */
    Var *rhs1;
    if (inst->ir.add.rhs1.id == CONST) {
        rhs1 = newvar(NULL, inst->ir.add.rhs1.constant.type, c);
        emit_mov(dll, rhs1, &inst->ir.add.rhs1);
    }
    else if (inst->ir.add.rhs1.var->var_type != VAR_REG) {
        rhs1 = newvar(NULL, inst->ir.add.rhs1.var->type, c);
        Var *rhs = inst->ir.add.rhs1.var;
        emit_ldr(dll, rhs1, rhs, 0, NULL, state, sc);
    }
    else rhs1 = inst->ir.add.rhs1.var;

    Var *rhs2;
    if (inst->ir.add.rhs2.id == CONST) {
        rhs2 = newvar(NULL, inst->ir.add.rhs2.constant.type, c);
        emit_mov(dll, rhs2, &inst->ir.add.rhs2);
    }
    else if (inst->ir.add.rhs2.var->var_type != VAR_REG) {
        rhs2 = newvar(NULL, inst->ir.add.rhs2.var->type, c);
        Var *rhs = inst->ir.add.rhs2.var;
        emit_ldr(dll, rhs2, rhs, 0, NULL, state, sc);
    }
    else rhs2 = inst->ir.add.rhs2.var;

    /* If lhs is a stack variable, create a tmp reg variable. */
    Var *lhs = inst->ir.add.lhs.var;
    Var *var = lhs;
    if (lhs->var_type != VAR_REG) var = newvar(NULL, lhs->type, c);

    /* Create ADD instruction. */
    emit_add(dll, var, rhs1, rhs2);

    /* If lhs is a stack variable, store to memory. */
    if (lhs->var_type != VAR_REG) {
        emit_str(dll, var, lhs, 0, NULL, state, sc);
    }
}

void lower(
    Inst *inst,
    DLL *new_insts,
    AliasState *state,
    SelectionContext *sc,
    Context *c
) {
    switch (inst->type) {
        case IR_COPY:
            lower_copy(inst, new_insts, state, sc, c);
            return;
        case ...:
            ...
        case IR_ADD:
            lower_add(inst, new_insts, state, sc, c);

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
