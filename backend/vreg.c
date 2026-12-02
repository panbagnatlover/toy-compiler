#include "vreg.h"

uint8_t get_reg_size(Reg r) {
    switch (r) {
        case REG_W0:
            return 4;
        case REG_X0:
            return 8;
        default:
    }
    return 0;
}

void create_use_def_chain(VReg *a, VReg *b) {
    if (is_def_of(a, b)) return;
    /* Create a new use obj, def obj, then link them. */
}
