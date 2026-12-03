/* Decision: store pt set in vmem itself. */
#ifndef H_VMEM
#define H_VMEM

#include "var.h"
#include "vreg.h"
#include "aliasmap.h"

typedef struct {
    uint8_t ind;  // Index of vmem in an instruction. Used for static execution profiling

    enum {
        VMEM_VAR,  // e.g., define var1 = 0x12345, then [var1]
        VMEM_REG,  // e.g., [SP, r]
        VMEM_CON   // e.g., [SP, #32]
    } type;

    union {
        struct {
            VReg vreg;     // Virtual register.
            Var var;       // Stack-allocated variable.
        } base;

        struct {
            VReg vreg;     // Virtual register.
            int constant;  // Integer constant.
        } offset;
    } aloc;                // Abstrack location.

    union {
        Reg base;
        struct {
            Reg reg;
            int constant;
        } offset;
    } sloc;                // Physical stack location.

    /* The # of bytes loaded from or stored to this vmem. */
    uint8_t size;

    Inst *inst;

    PointToSet pt_set;  // TODO: include here?
} VMem;

AliasType alias(VMem *a, VMem *b);

#endif
