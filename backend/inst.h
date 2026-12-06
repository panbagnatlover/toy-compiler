/* Instruction as doubly linked list. */
#ifndef H_INSTRUCTION
#define H_INSTRUCTION

#include <stdlib.h>
#include <stdbool.h>
#include "dll.h"
#include "operand.h"
#include "vreg.h"
#include "instprofile.h"

typedef struct Block;

typedef enum {
    /* IR instruction types */

    /* Machine instruction types */
    INST_ADD,
    INST_SUB,
    INST_LDR,
    INST_STR
} InstType;

/* TODO: decide whether to keep
 * machine instruction in the same type
 * or separate it out in its own type.
 * Leaning separating it out in its own type. */
/* TODO: Inst needs to have predecessors and successors. */
/* Extension of DDLElem. */
typedef struct {
    DLLElem *next;
    DLLElem *prev;

    size_t ind;  // Arena index.
    InstType type;
    VReg vregs[MAX_OPERAND];
    bool has_vmem;  // Has memory operation.

    union {
        struct {
            void *des; /* Not used after block construction. */
        } jump;  // TODO - go in tmp inst info

        struct {
            void *des; /* Not used after block construction. */
        } cond;  // TODO - go in tmp inst info

        struct {
            VMem vmem;
        } ldr;
    } inst;

    bool is_leader;  // TODO - go in tmp inst info

    Block *block;
} Inst;

void emit(Inst *inst);

#endif
