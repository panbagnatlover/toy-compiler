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

    union {
        Var *global_var;  // Global static variable.

        struct {
            enum {
                VMEM_BASE_VREG,
                VMEM_BASE_VAR
            } base_type;

            enum {
                VMEM_OFFSET_VREG,
                VMEM_OFFSET_CONS
            } offset_type;
            union {
                VReg *vreg;     // Virtual register.
                Var *var;       // Stack-allocated variable.
            } base;

            union {
                VReg *vreg;     // Virtual register.
                int constant;   // Integer constant.
            } offset;
        } aloc;

        // TODO - global variable
        struct {
            Reg base;
            union {
                Reg reg;
                int constant;
            } offset;
        } sloc;
    } loc;

    uint8_t size;  // The # of bytes loaded from or stored to this vmem.
    Inst *inst;
} VMem;

#endif
