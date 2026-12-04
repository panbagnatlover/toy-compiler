/* Decision: store pt set in vmem itself. */
#ifndef H_VMEM
#define H_VMEM

#include "var.h"
#include "vreg.h"
#include "aliasmap.h"

typedef struct {
    uint8_t ind;  // Index of vmem in an instruction. Used for static execution profiling

    enum {
        VMEM_VAR,   // e.g., define var1 = 0x12345, then [var1]
        VMEM_ALOC,  // abstract location, e.g., [x, y]
        VMEM_SLOC   // stack location, e.g., [SP, #4]
    } type;

    enum {
        VMEM_BASE_REG,
        VMEM_BASE_VREG,
        VMEM_BASE_VAR
    } base_type;

    enum {
        VMEM_OFFSET_REG,
        VMEM_OFFSET_VREG,
        VMEM_OFFSET_CON
    } offset_type;

    struct {
        union {
            VReg *vreg;     // Virtual register.
            Var *var;       // Stack-allocated variable.
        } base;

        union {
            VReg *vreg;     // Virtual register.
            int constant;   // Integer constant.
        } offset;
    } aloc;                 // Abstrack location.

    struct {
        Reg base;
        union {
            Reg reg;
            int constant;
        } offset;
    } sloc;                 // Physical stack location.

    /* The # of bytes loaded from or stored to this vmem. */
    uint8_t size;

    Inst *inst;

    PointToSet pt_set;  // TODO: include here?
} VMem;

AliasType alias(VMem *a, VMem *b);

#endif
