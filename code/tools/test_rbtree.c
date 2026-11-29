#include <rbtree.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
struct item { int key; struct rb_node node; };
static struct item items[127];
static int count;
static int check(struct rb_node *n, struct rb_node *parent, int lo, int hi) {
    if (n == NULL) return 1;
    struct item *i = to_struct(n, struct item, node);
    assert(n->parent == parent && i->key > lo && i->key < hi);
    if (n->red) assert((!n->left || !n->left->red) && (!n->right || !n->right->red));
    count++;
    int l = check(n->left, n, lo, i->key), r = check(n->right, n, i->key, hi);
    assert(l == r); return l + !n->red;
}
static void verify(struct rb_root *r, int expected) {
    assert(!r->node || !r->node->red); count = 0;
    check(r->node, NULL, -1, 1000); assert(count == expected);
    int last = -1, seen = 0;
    for (struct rb_node *n = rb_first(r); n; n = rb_next(n)) {
        int k = to_struct(n, struct item, node)->key;
        assert(k > last); last = k; seen++;
    }
    assert(seen == expected);
}
static void insert(struct rb_root *r, struct item *i) {
    struct rb_node **link = &r->node, *parent = NULL;
    while (*link) {
        parent = *link;
        struct item *other = to_struct(parent, struct item, node);
        link = i->key < other->key ? &parent->left : &parent->right;
    }
    rb_link_node(&i->node, parent, link); rb_insert_color(&i->node, r);
}
int main(void) {
    uint32_t seed = 2412932;
    for (int round = 0; round < 100; round++) {
        struct rb_root r = {0}; int order[127]; memset(items, 0, sizeof(items));
        for (int i = 0; i < 127; i++) { items[i].key = i; order[i] = i; }
        for (int i = 126; i > 0; i--) {
            seed = seed * 1664525U + 1013904223U; int j = seed % (i + 1);
            int t = order[i]; order[i] = order[j]; order[j] = t;
        }
        verify(&r, 0);
        for (int i = 0; i < 127; i++) { insert(&r, &items[order[i]]); verify(&r, i + 1); }
        for (int i = 126; i > 0; i--) {
            seed = seed * 1664525U + 1013904223U; int j = seed % (i + 1);
            int t = order[i]; order[i] = order[j]; order[j] = t;
        }
        for (int i = 0; i < 127; i++) { rb_erase(&items[order[i]].node, &r); verify(&r, 126 - i); }
    }
    cprintf("RB tree: 25400 random insert/erase operations, all invariants PASS\n");
    return 0;
}
