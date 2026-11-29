#ifndef __LIBS_RBTREE_H__
#define __LIBS_RBTREE_H__
#include <defs.h>
/* Intrusive red-black tree. Callers own ordering and node lifetimes. */
struct rb_node { struct rb_node *parent, *left, *right; bool red; };
struct rb_root { struct rb_node *node; };
void rb_link_node(struct rb_node *node, struct rb_node *parent, struct rb_node **link);
void rb_insert_color(struct rb_node *node, struct rb_root *root);
void rb_erase(struct rb_node *node, struct rb_root *root);
struct rb_node *rb_first(const struct rb_root *root);
struct rb_node *rb_next(const struct rb_node *node);
#endif
