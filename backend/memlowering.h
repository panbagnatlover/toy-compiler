/* Module of functions that lowers variables / memory
 * to virtual registers and stack locations. */
#ifndef H_MEM_LOWERING
#define H_MEM_LOWERING

#include "array.h"
#include "aliasmap.h"
#include "context.h"
#include "allocation.h"

#define STACK_ALIGNMENT 16
#define REG_ALIGNMENT 8

void tag_var_type(Array *blocks);
ErrCode mem2reg(Array *blocks, AliasState *alias_state);
void var2stack(Array *blocks, Context *c);

#endif
