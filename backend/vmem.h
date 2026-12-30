/* Decision: store pt set in vmem itself. */
#ifndef H_VMEM
#define H_VMEM

#include "var.h"
#include "vreg.h"
#include "aliasmap.h"

typedef struct {
    uint8_t ind;  // TODO: needed? Index of vmem in an instruction. Used for static execution profiling

    enum {
        VMEM_VAR,   // e.g., define var1 = 0x12345, then [var1]
        VMEM_LOC    // stack location, e.g., [SP, #4]
    } type;

    union {
        Var *global_var;  // Global static variable.

        struct {
            enum {
                VMEM_BASE_VAR,
                VMEM_BASE_REG
            } base_type;

            union {
                Var *var_base;
                Reg reg_base;
            };

            enum {
                VMEM_OFFSET_VAR,
                VMEM_OFFSET_REG,
                VMEM_OFFSET_CONS
            } offset_type;

            union {
                Var *var_offset;  // Virtual register offset.
                Reg reg_offset;   // Register offset.
                int cons_offset;  // Integer constant offset.
            };
        } loc;
    };

    uint8_t size;  // The # of bytes loaded from or stored to this vmem.
    Inst *inst;
} VMem;

#endif

// c = &a
// b = &c
// d = &a + 1
// *c = 1
// *d = 2
// ADD t, a_loc
// STR t, c_loc 
// ADD t2, c_loc
// MOV b, t2
// LDR t3, c_loc
// STR #1, [t3] -> 
