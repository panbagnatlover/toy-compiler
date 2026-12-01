#ifndef H_PROFILING
#define H_PROFILING

#include "loop.h"

Array *loop_profiling(LoopContext *lc);
Array *block_profiling(Array *blocks, LoopContext *lc, Array *loop_weights);

#endif
