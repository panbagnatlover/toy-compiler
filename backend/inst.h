/* Instruction as doubly linked list. */
#ifndef H_INSTRUCTION
#define H_INSTRUCTION

#include <stdlib.h>
#include <stdbool.h>
#include "dll.h"
#include "operand.h"
#include "vreg.h"
#include "vmem.h"
#include "instprofile.h"

typedef enum {
    /* IR instruction types */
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

    /* Machine instruction types */
    INST_LDR,
    INST_STR,
    INST_MOV,
    INST_FMOV,
    INST_ADD,
    INST_SUB
} InstType;

/* IR instructions. */
typedef struct {
    union {
        struct {
            Operand lhs;
            Operand rhs;
        } copy;

        struct {
            Operand lhs;
            Operand rhs1;
            Operand rhs2;
        } add;

    };
} IRInst;

/* Machine instructions. */
typedef struct {
    VReg vregs[MAX_OPERAND];
    bool has_vmem;  // Whether the instruction has memory operation. Used to create MemChain.

    union {
        struct {
            bool imm;  // Whether RHS is a constant.
            int int_c;  // Unpopulated if imm == false.
        } mov;

        struct {
            bool imm;
            float fp_c;
        } fmov;

        struct {
            VMem vmem;
        } str;

        struct {
            void *des; /* Not used after block construction. */
        } jump;  // TODO - go in tmp inst info

        struct {
            void *des; /* Not used after block construction. */
        } cond;  // TODO - go in tmp inst info

        struct {
            VMem vmem;
        } ldr;
    };
} MInst;

/* Extension of DDLElem. */
typedef struct {
    DLLElem *next;
    DLLElem *prev;

    size_t ind;     // Arena index.
    InstType type;  // Instruction type.
    union {
        IRInst ir;
        MInst mc;
    };
} Inst;

void emit(Inst *inst);

#endif
