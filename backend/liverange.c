

        /* Store liveness info in Slot objects. */
        for (int i = 0; i < blocks->size; i++) {
            Block *block = blocks[i];
            LivenessDFAObject *obj = &objs[i];
            BitArray *live = obj->out;

            /* Create a new slot object from the live out set. */
            Slot *slot = create_slot(c->slots);
            slot->live_set = live;
            slot->inst = NULL;
            push_dll_elem(slot, &(c->block_to_slots[block->ind]));

            BitArray *tmp_def = bitarray();
            BitArray *tmp_use = bitarray();

            /* For each instruction, create a corresponding
             * slot object from liveness information and
             * set up linkage. The index to each slot object
             * represents the order of the instruction in a
             * block. */
            for (each inst backwards) {
                set_def_vreg(inst, tmp_def);
                set_use_vreg(inst, tmp_use);
                live = tmp_use U (live - tmp_def);

                reset_bitarray(tmp_def);
                reset_bitarray(tmp_use);

                Slot *slot = create_slot(c->slots);
                slot->live_set = live;
                slot->inst = inst;
                c->inst_to_slot[inst->ind] = slot;
                insert_dll_elem(slot, NULL, &(c->block_to_slots[block->ind]);
            }
        }

/* Example: be careful with MOV insertion at
 * arbitrary program points */
x = 1
y = x
if (cond) goto L1
x = 2
y = x
L1: z = x

x = 1
y = x
x2 = x
if (cond) goto L1
x2 = 2
y = x2
L1: z = x2

/* Example: Hot loop splitting - single loop */
x = 1
y = x
loop start: x = x + 1
if (cond) goto L1
z = x * 2
L1: y = x * 2
if (cond) goto loop start
z = x

x = 1
y = x
x2 = x
loop start: x2 = x2 + 1
if (cond) goto L1
z = x2 * 2
L1: y = x2 * 2
if (cond) goto loop start
x = x2
z = x

/* Example: hot loop splitting - nested loop */
x = 1
y = x
loop 1: x = x + 1
if (cond) goto loop 1
x = x * 2
y = x - 1
if (cond) goto loop 1
...

x = 1
y = x
x2 = x
loop 1: x2 = x2 + 1
if (cond) goto loop 1
x = x2
x = x * 2
y = x - 1
if (cond) goto L3
...
L3: x2 = x
goto loop 1

/* Example: long range splitting */
x = 2
if (cond) goto L1
x = 1
y = x
... (no x)
if (cond) goto L2
L1: z = x
x = 4
L2: y = x

x = 2
if (cond) goto L1
x = 1
y = x
... (no x)
x2 = x
if (cond) goto L2
L1: z = x2
x2 = 4
L2: y = x2

/* Example: intra block splitting */
x = 1
y = x
z = x + y
x = 2

x = 1
y = x
x2 = x
z = x2 + y

if (cond) goto L1
x = 1
y = x
x2 = x
z = x2 + y
x2 = 2
x = x2
L1: z = x


/* Vreg rewrite + spill code gen.
 * TODO: need proof that, to ensure correctness,
 * it is sufficient to ensure that all vregs on live_out
 * are assigned to their allocated regs / spill
 * on block exit. That way, we can safely assume
 * that all vregs on live_in are assigned to their
 * allocated regs / spill on block entry.
 * 
 * E.g., in the following example, both block
 * ordering renders correct code because y, z
 * cannot share the same register:
 * 
 *  y = 1
 *  |    \
 * z = 2 |
 *  |    /
 *  x = y
 * 
 * y = 1
 * if cond goto L1
 * z = 2
 * L1: x = y
 * 
 * y = 1
 * if cond goto L2
 * L1: x = y
 * ...
 * L2: z = 2
 * goto L1
 * */
for each block {

    size_t slot = 0;

    for (each instruction) {
        if (MOV instruction) {
            if (RHS == LHS) remove instruction, continue;
            if (RHS not spilled, LHS not spilled) {
                rewrite MOV assignment[LHS], assignment[RHS];
                continue;
            }
            if (RHS spilled, LHS not spilled) {
                rewrite LD assignment[LHS], RHS.location;
                continue;
            }
            if (LHS spilled, RHS not spilled) {
                rewrite ST LHS.location, assignment[RHS];
                continue;
            }
            else {
                if free register {
                    rewrite to LD register, RHS.location;
                    insert ST register, LHS.location;
                }
                else {
                    take any register, get vreg in slot before;
                    insert ST register, vreg.location;
                    rewrite to LD register, RHS.location;
                    insert ST register, LHS.location;
                    insert LD register, vreg.location;
                }
            }

            continue;
        }

        tmp = Map();
        evicted = Set();

        free_regs = get free registers at slot before;

        for each RHS vreg

            Reg register = assignment[RHS];

            if (register) rewrite vreg to register in instruction;

            else
                if (RHS == tmp[vreg] for another assigned vreg RHS)
                    register = tmp[vreg];
                    rewrite vreg to register;
                else if (free_reg not empty)
                    register = first free reg;
                    insert LD register, vreg.location;
                    rewrite vreg to register in instruction;
                    tmp[vreg] = register;
                    free_reg.remove(register);
                else
                    // TODO: handle RHS in conditional branch inst, cannot evict and reload
                    /* Note that if a vreg is live in slot before
                     * but dead after, it must be used in the current
                     * instruction. So, when evicting vregs, we don't
                     * need to consider the case where an evicted vreg
                     * can be dead after. */
                    find a register where assignment[RHS] != register and tmp[RHS] != register for any RHS, and evict the current held vreg;
                    insert ST register, evicted vreg location;
                    evicted.add(evicted reg);
                    insert LD register, vreg;
                    rewrite vreg to register in instruction;
                    tmp[vreg] = register;

        Reg register = assignment(LHS);

        if (register) {
            rewrite vreg to register in instruction;
        }
        else 
            if free_reg not empty
                register = first free reg;
                free_reg.remove(register);
            else if any unspilled vreg is live in slot before and dead in slot after
                register = assignment[vreg];
            else if a RHS variable is spilled /* can be itself */
                register = tmp[RHS];
            else
                find any register where assignment[RHS] != register and tmp[RHS] != register, evict the variable held
                insert ST register, evicted vreg;
                evicted.add(evicted reg);

            rewrite LHS to register;
            insert ST register, vreg.location;

        for each evicted vreg
            insert LD assignment[vreg], vreg.location;

        slot++;
    }

    /* By design, all live_outs are in their proper place already. */
}
