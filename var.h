/* Variables. Flow insensitive. */

#ifndef H_VAR
#define H_VAR

#include <stdbool.h>
#include "type.h"
#include "dict.h"

// TODO: for any global variable, set a dict. E.g., to handle raw address.

typedef struct {
    enum { VAR_REG, VAR_LOC, VAR_SPILLED } var_type;  // Needed on var. Flow insensitive attribute.
    int ind;  // TODO: every var must be indexed
    bool is_temp; /* TODO - may not need this */
    char *name;  // TODO: no need for this
    Type *type;
} Var;

typedef struct {
    Dict *dict;
    size_t parent_ind;
} SymTable;

/* Tag each var as reg or stack variable. */
void tag_var_type(Array *blocks) {
    initialize every var as VAR_REG;

    for (each block) {
        for (each inst) {
            switch (inst->type) {
                case a = &b:
                    b->var->type = VAR_LOC;
                    break;
                ...
            }
        }
    }
}

#endif
