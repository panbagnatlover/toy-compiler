/* Sorted array. */
#ifndef H_SARRAY
#define H_SARRAY

#include <stdlib.h>

typedef void (*SortFunc)(void *arr);

typedef struct {
    void *arr;
    size_t size;
    SortFunc sort_func;
} SArray;

#endif
