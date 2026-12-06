#include "dominator.h"

/* Create a dominator tree.
 * Note that, in a reducible CFG, when blocks are
 * assigned a reverse postorder number, a block's
 * predecessor must have a rpo number smaller than
 * the block's rpo number unless it leads to
 * a backedge. In addition, a dominator of a block
 * must have a rpo number smaller than the block's
 * rpo number unless it is the entry block.
 * Furthermore, a block's immediate dominator
 * can be inferred from the dominators of its
 * non-backedge predecessors. Therefore, we can
 * safely identify dominators in reverse postorder. */
void init_dominator(Array *blocks, Context *c) {
    init_array(sizeof(size_t), blocks->size, &c->dominator);

    Block **rpo_arr = (Block **) blocks->arr;
    size_t *dom_arr = (size_t *) c->dominator.arr;

    /* Dominator of the entry block is the entry block. */
    dom_arr[0] = 0;

    for (size_t i = 1; i < blocks->size; i++) {
        Block *block = rpo_arr[i];
        Block **preds = (Block **) block->predecessors.arr;
        /* If a block has only one predecessor, then the
         * predecessor is the block's immediate dominator. */
        if (block->predecessors.size == 1) {
            dom_arr[i] = preds[0]->rpo_num;
            continue;
        }
        /* Else, find the least common ancestor of
         * predecessors in the dominator tree. */
        size_t lca = i;
        for (size_t p = 0; p < block->predecessors.size; p++) {
            size_t p_ind = preds[p]->rpo_num;
            if (p_ind < i && lca == i) lca = p_ind;
            else if (p_ind < i) lca = _find_lca(lca, p_ind, dom_arr);
        }
        dom_arr[i] = lca;
    }
}

size_t _find_lca(size_t a, size_t b, size_t *arr) {
    while (a != b) {
        if (a > b) { a = arr[a]; continue; }
        b = arr[b];
    }
    return a;
}

/* Returns true if block a dominates block b. */
bool dominate_block(Block *a, Block *b, size_t *arr) {
    size_t b_ind = b->rpo_num;
    while (b_ind > a->rpo_num) b_ind = arr[b_ind];
    return b_ind == a->rpo_num;
}

/* Returns true if inst a dominates inst b. */
bool dominate_inst(Inst *a, Inst *b, size_t *arr) {
    if (!dominate_block(a->block, b->block, arr)) return false;
    if (a->block == b->block) {
        while (a && a != b) a = a->next;
        return a == b;
    }
    return true;
}
