#include "vreg.h"
#include "memlowering.h"

/* Tag each variable as reg or stack variable. A variable
 * must be allocated on the stack if:
 * 1) its address is explicitly taken, e.g., x = &y;
 * 2) it is the base of an array or struct. */
void tag_var_type(Array *blocks) {
    // TODO: ensure when creating variables, var_type is
    // initialized as VAR_REG.

    for (each block) {
        for (each inst) {
            switch (inst->type) {
                case a = &b:
                    b->var->var_type = VAR_LOC;
                    break;
                case a[i] = b:
                    a->var->var_type = VAR_LOC;
                    break;
                ...
            }
        }
    }
}

/* Constant propagation + register promotion. */
ErrCode mem2reg(Array *blocks, AliasState *alias_state) {
    for (block in blocks) {
        for (each inst) {
            /* If LHS MUST= a value, change the instruction
             * to a copy instruction and assign LHS that value.
             * If the resulting instruction yields semantic error,
             * e.g., *1 = a, raise error. */
            if (lhs) {
                MemStateObj *obj = get_mem_state(lhs->var, 0);
                if (obj->val_set.val_type == MUST_VAL) {
                    change inst to lhs = val;
                }
            }
            /* If RHS MUST= a value, replace RHS with that value.
             * If the resulting instruction yields semantic error,
             * e.g., y = &1, raise error. */
            for (each used var operand) {
                MemStateObj *obj = get_mem_state(operand.var, 0);
                if (obj->val_set.val_type == MUST_VAL) {
                    change var operand to constant;
                }
            }

            /* if instruction is of the form *p = y,
             * and pt(p) MUST= {x}, then rewrite the
             * instruction to x = y. */
            if (inst->type == INST_LHS_DEREF) {
                MemStateObj *obj = get_mem_state(lhs.var, 0);
                if (obj->pt_set.pt_type != MUST_MEM) continue;
                MemStateObj *n = first item in pt_set;
                if (n->mem.type == ERR_MEM) {
                    raise error("attempting to dereference a variable of type {lhs.var->type}.");
                    continue; // TODO: failure mode
                }
                else if (n->mem.offset.value = 0) {
                    change inst to copy inst and replace lhs with n->mem.base;
                }
            }
            /* If instruction is of the form x = *p,
             * and pt(p) MUST= {y}, then rewrite the
             * instruction to x = y. */
            else if (inst->type == INST_RHS_DEREF) {
                MemStateObj *obj = get_mem_state(rhs.var, 0);
                if (obj->pt_set.pt_type != MUST_MEM) continue;
                MemStateObj *n = first item in pt_set;
                if (n->mem.type == ERR_MEM) {
                    raise error("attempting to dereference a variable of type {lhs.var->type}.");
                    continue; // TODO: failure mode
                }
                else if (n->mem.offset.value = 0) {
                    change inst to copy inst and replace rhs with n->mem.base;
                }
            }
        }
    }

    return ErrCode;
}

void prologue(Block *b_entry, size_t offset, RegAllocContext *c) {
    Inst *inst;
    /* Save callee-managed register state. */
    offset = (offset + REG_ALIGNMENT - 1) & ~(REG_ALIGNMENT - 1);
    for (uint8_t r = 0; r < NUM_REG; r++) {
        if (c->used_callee_saved_reg[r]) {
            inst = STR r, [SP, offset];
            push_dll_elem(&inst, &b_entry->insts);
            offset += reg size;
        }
    }

    /* Align SP frame. */
    offset += 16;
    size_t stack_size = (offset + STACK_ALIGNMENT - 1) & ~(STACK_ALIGNMENT - 1);

    /* Execute the following:
     * Store previous frame FP's value at SP - 8;
     * Copy SP - 8 to current frame's FP;
     * Move current frame's SP to top of the stack. */
    inst = ADD FP, SP, #(stack_size - 16);
    insert_dll_elem(inst, b_entry->insts.head, &b_entry->insts);
    inst = STP FP, LR, [SP, #(stack_size - 16)];
    insert_dll_elem(inst, b_entry->insts.head, &b_entry->insts);
    inst = SUB SP, SP, stack_size;
    insert_dll_elem(inst, b_entry->insts.head, &b_entry->insts);
}

/* Generate epilogue. */
size_t epilogue(Block *b_exit, size_t offset, size_t stack_size, RegAllocContext *c) {
    Inst *inst;
    /* Restore callee-managed register state. */
    offset = (offset + REG_ALIGNMENT - 1) & ~(REG_ALIGNMENT - 1);
    for (uint8_t r = 0; r < NUM_REG; r++) {
        if (c->used_callee_saved_reg[r]) {
            inst = LDR r, [SP, offset];
            push_dll_elem(&inst, &b_exit->insts);
            offset += reg size;
        }
    }

    inst = LDP FP, LR, [SP, #(stack_size - 16)];
    push_dll_elem(&inst, &b_exit->insts);
    inst = ADD SP, SP, #stack_size;
    push_dll_elem(&inst, &b_exit->insts);
    inst = RET;
    push_dll_elem(&inst, &b_exit->insts);

    return offset;
}

size_t var2stack(Array *blocks, Context *c) {
    size_t curr_offset = 0;  // 0 byte from SP

    /* For each stack-allocated variable, assign it
     * a stack offset location. */
    for (block in blocks) {
        for (each inst) {
            for (each stack allocated var) {
                if (
                    (var->var_type == VAR_STACK || var->var_type == VAR_SPILLED)
                    && var->loc.offset == -1
                ) {
                    /* Assess alignment need of the variable
                     * and adjust offset accordingly. */
                    curr_offset = (curr_offset + var->type->align - 1) & ~(var->type->align - 1);
                    /* Assign variable offset location. */
                    var->loc.offset = curr_offset;
                    /* Allocate the size of the variable. Since
                     * our backend design is not memory safe,
                     * note that accessing outside the field of
                     * a variable may corrupt memory on the stack. */
                    curr_offset += var->type->width;
                }
            }
            /* Legalize the instruction based on
             * constraint of ISA. */
            switch (inst->type) {
                case LDR r, x:
                    legalize_ldr(inst, block);
                default:
            }
        }
    }
    return curr_offset;
}

void legalize_ldr(Inst *inst, Block *block) {
    if (x is stack variable) {
        if (offset within bounds) {
            replace inst into LDR r, [SP, #offset];
        }
        else if (offset out of bounds) {
            // Example below: load offset to X16 and insert
            // the instructions, something like that
            DLL tmp = mov_uint64(REG_X16, offset);
            merge_dll(&tmp, inst, &block->insts);
            replace inst into LDR r, [SP, REG_X16];
        }
        ...
    }
    ...
}

/* Create instruction chain that moves
 * a 64-bit constant to register. */
DLL mov_uint64(Reg reg, uint64_t val) {
    // TODO
}

