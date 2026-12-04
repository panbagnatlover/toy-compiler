#ifndef H_SELECTION
#define H_SELECTION

#include "array.h"
#include "context.h"

#define MAX_PROCESS_COUNT 5

typedef struct {
    enum { CHAIN_USE, CHAIN_DEF } type;
    union {
        DLL use_chain;
        DLL def_chain;
    } chain;
    VReg *owner;
} Chain;

typedef struct {
    DLLElem *next;
    DLLElem *prev;
    Use *use;
    Chain *chain;
} Def;

typedef struct {
    DLLElem *next;
    DLLElem *prev;
    Def *def;
    Chain *chain;
} Use;

void selection(Array *blocks, Context *c);

#endif
