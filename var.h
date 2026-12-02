/* Variables. Flow insensitive. */

#ifndef H_VAR
#define H_VAR

#include <stdbool.h>
#include "type.h"
#include "dict.h"

typedef struct {
    enum { VAR_REG, VAR_RAW_ADDR, VAR_STACK, VAR_SPILLED } var_type;  // Needed on var. Flow insensitive attribute.
    int ind;  // TODO: every var must be indexed
    bool is_temp; /* TODO - may not need this */
    char *name;  // TODO: no need for this
    Type *type;
    union {
        size_t addr;  // raw address
        int offset;  // unset = -1;
    } loc;
} Var;

typedef struct {
    Dict *dict;
    size_t parent_ind;
} SymTable;

#endif
