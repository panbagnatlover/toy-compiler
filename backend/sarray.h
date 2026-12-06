/* Sorted array. */
#ifndef H_SARRAY
#define H_SARRAY

typedef void (*SortFunc)(void *arr);

typedef struct {
    void *arr;
    size_t size;
    SortFunc sort_func;
} SArray;

size_t find_insertion_pt_sarray(void *obj, SArray *array);
void insert_sarray(void *obj, SArray *array);
void remove_sarray(void *obj, SArray *array);

#endif
