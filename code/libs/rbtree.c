#include <rbtree.h>

static bool red(struct rb_node *n) { return n && n->red; }
static void replace(struct rb_root *root, struct rb_node *old, struct rb_node *n) {
    if (!old->parent) root->node = n;
    else if (old == old->parent->left) old->parent->left = n;
    else old->parent->right = n;
    if (n) n->parent = old->parent;
}
static void rotate_left(struct rb_node *n, struct rb_root *root) {
    struct rb_node *r = n->right;
    n->right = r->left; if (r->left) r->left->parent = n;
    replace(root, n, r); r->left = n; n->parent = r;
}
static void rotate_right(struct rb_node *n, struct rb_root *root) {
    struct rb_node *l = n->left;
    n->left = l->right; if (l->right) l->right->parent = n;
    replace(root, n, l); l->right = n; n->parent = l;
}
void rb_link_node(struct rb_node *n, struct rb_node *p, struct rb_node **link) {
    n->parent = p; n->left = n->right = NULL; n->red = 1; *link = n;
}
void rb_insert_color(struct rb_node *n, struct rb_root *root) {
    while (n->parent && n->parent->red) {
        struct rb_node *p = n->parent, *g = p->parent;
        if (p == g->left) {
            struct rb_node *u = g->right;
            if (red(u)) { p->red = u->red = 0; g->red = 1; n = g; continue; }
            if (n == p->right) { rotate_left(p, root); n = p; p = n->parent; }
            p->red = 0; g->red = 1; rotate_right(g, root);
        } else {
            struct rb_node *u = g->left;
            if (red(u)) { p->red = u->red = 0; g->red = 1; n = g; continue; }
            if (n == p->left) { rotate_right(p, root); n = p; p = n->parent; }
            p->red = 0; g->red = 1; rotate_left(g, root);
        }
    }
    root->node->red = 0;
}
struct rb_node *rb_first(const struct rb_root *root) {
    struct rb_node *n = root->node;
    if (n) while (n->left) n = n->left;
    return n;
}
struct rb_node *rb_next(const struct rb_node *node) {
    struct rb_node *n = (struct rb_node *)node;
    if (n->right) { n = n->right; while (n->left) n = n->left; return n; }
    struct rb_node *p = n->parent;
    while (p && n == p->right) { n = p; p = p->parent; }
    return p;
}
static void erase_fix(struct rb_node *n, struct rb_node *p, struct rb_root *root) {
    while (n != root->node && !red(n)) {
        if (n == p->left) {
            struct rb_node *s = p->right;
            if (red(s)) { s->red = 0; p->red = 1; rotate_left(p, root); s = p->right; }
            if (!s) { n = p; p = n->parent; continue; }
            if (!red(s->left) && !red(s->right)) {
                s->red = 1; n = p; p = n->parent;
            } else {
                if (!red(s->right)) {
                    if (s->left) s->left->red = 0;
                    s->red = 1; rotate_right(s, root); s = p->right;
                }
                s->red = p->red; p->red = 0;
                if (s->right) s->right->red = 0;
                rotate_left(p, root); n = root->node; p = NULL;
            }
        } else {
            struct rb_node *s = p->left;
            if (red(s)) { s->red = 0; p->red = 1; rotate_right(p, root); s = p->left; }
            if (!s) { n = p; p = n->parent; continue; }
            if (!red(s->left) && !red(s->right)) {
                s->red = 1; n = p; p = n->parent;
            } else {
                if (!red(s->left)) {
                    if (s->right) s->right->red = 0;
                    s->red = 1; rotate_left(s, root); s = p->left;
                }
                s->red = p->red; p->red = 0;
                if (s->left) s->left->red = 0;
                rotate_right(p, root); n = root->node; p = NULL;
            }
        }
    }
    if (n) n->red = 0;
}
void rb_erase(struct rb_node *z, struct rb_root *root) {
    struct rb_node *y = z, *x, *parent;
    bool was_red = y->red;
    if (!z->left) {
        x = z->right; parent = z->parent; replace(root, z, x);
    } else if (!z->right) {
        x = z->left; parent = z->parent; replace(root, z, x);
    } else {
        y = z->right; while (y->left) y = y->left;
        was_red = y->red; x = y->right;
        if (y->parent == z) {
            parent = y; if (x) x->parent = y;
        } else {
            parent = y->parent; replace(root, y, x);
            y->right = z->right; y->right->parent = y;
        }
        replace(root, z, y); y->left = z->left; y->left->parent = y; y->red = z->red;
    }
    if (!was_red) erase_fix(x, parent, root);
    z->parent = z->left = z->right = NULL; z->red = 0;
}
