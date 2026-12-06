#ifndef H_DOMINATOR
#define H_DOMINATOR

#include "array.h"
#include "context.h"
#include "inst.h"
#include "block.h"

void init_dominator(Array *blocks, Context *c);
bool dominate_block(Block *a, Block *b, size_t *arr);
bool dominate_inst(Inst *a, Inst *b, size_t *arr);

#endif
