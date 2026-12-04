#ifndef H_ALIASMAP
#define H_ALIASMAP

#include "array.h"
#include "arena.h"
#include "sarray.h"
#include "dfa.h"
#include "memory.h"
#include "var.h"

#define VAL_K_THRES 10
#define MEM_K_THRES 10

typedef enum {
    NO_VAL = 0,
    MUST_VAL,
    MUST_NAI,
    MAY_VAL,
    MAY_NAI,
    MAY_ALL_VAL,
    MAY_ALL_NAI
} ValType;

typedef enum {
    NO_MEM = 0,
    MUST_MEM,
    MAY_MEM,
    MAY_ALL_MEM
} PTType;

typedef enum {
    NO_ALIAS = 0,
    MUST_ALIAS,
    MAY_ALIAS
} AliasType;

typedef struct {
    ValType val_type;
    bool nai;
    union {
        bool all;
        Val val;
        Array vals;  // Capped to VAL_K_THRES
    } vals;
} ValSet;

typedef struct {
    PTType pt_type;
    bool err;
    bool all;
    union {
        MemStateObj *obj;
        SArray objs;
    } mems;
} PointToSet;

typedef struct {
    size_t ind;  // Arena ind.
    Memory mem;
    PointToSet pt_set;
    ValSet val_set;
} MemStateObj;

typedef struct {
    Arena objs;
    /* Array of arrays of MemStateObj *. The outer array
     * is fixed to the size of the var arena. Each inner
     * array represents MemStateObj *'s with the same
     * var base. */
    Array map;
} AliasState;

MemStateObj *get_mem(Var *var, Val offset, AliasState *state);
AliasState *alias_analysis(Array *blocks);

#endif
