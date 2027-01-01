/*
 * reactos_rtl_ext.c — NT10 x64 RTL RB-tree node helpers.
 *
 * Implements Windows ntdll/ntoskrnl RtlRbInsertNodeEx / RtlRbRemoveNode on
 * RTL_BALANCED_NODE / RTL_RB_TREE (same red-black algorithm as Wine's
 * sdk/include/wine/rbtree.h, adapted to the Windows ParentValue low-bit
 * encoding: bit0 = Red, bits[1:0] reserved, parent pointer aligned).
 */
#include "reactos_port.h"

#define EXPORT __declspec(dllexport)

static inline u64 rb_pv(const RTL_BALANCED_NODE *n)
{
    return n->DUMMYUNIONNAME2.ParentValue;
}
static inline RTL_BALANCED_NODE *rb_parent(const RTL_BALANCED_NODE *n)
{
    return (RTL_BALANCED_NODE *)(rb_pv(n) & ~(u64)RTL_BALANCED_NODE_RESERVED_PARENT_MASK);
}
static inline void rb_set_parent_only(RTL_BALANCED_NODE *n, RTL_BALANCED_NODE *p)
{
    n->DUMMYUNIONNAME2.ParentValue = (u64)p | (rb_pv(n) & RTL_BALANCED_NODE_RESERVED_PARENT_MASK);
}
static inline int rb_is_red(const RTL_BALANCED_NODE *n)
{
    return n && (rb_pv(n) & 1u);
}
static inline void rb_set_red(RTL_BALANCED_NODE *n, int red)
{
    n->DUMMYUNIONNAME2.ParentValue = (rb_pv(n) & ~(u64)1) | (red ? 1u : 0u);
}
static inline void rb_set_color_from(RTL_BALANCED_NODE *dst, RTL_BALANCED_NODE *src)
{
    dst->DUMMYUNIONNAME2.ParentValue =
        (rb_pv(dst) & ~(u64)RTL_BALANCED_NODE_RESERVED_PARENT_MASK) |
        (rb_pv(src) & RTL_BALANCED_NODE_RESERVED_PARENT_MASK);
}

static void rb_rotate_left(RTL_RB_TREE *Tree, RTL_BALANCED_NODE *e)
{
    RTL_BALANCED_NODE *right = e->Children[1];
    RTL_BALANCED_NODE *parent = rb_parent(e);

    if (!parent) Tree->Root = right;
    else if (parent->Children[0] == e) parent->Children[0] = right;
    else parent->Children[1] = right;
    rb_set_parent_only(right, parent);

    e->Children[1] = right->Children[0];
    if (e->Children[1]) rb_set_parent_only(e->Children[1], e);
    right->Children[0] = e;
    rb_set_parent_only(e, right);
}

static void rb_rotate_right(RTL_RB_TREE *Tree, RTL_BALANCED_NODE *e)
{
    RTL_BALANCED_NODE *left = e->Children[0];
    RTL_BALANCED_NODE *parent = rb_parent(e);

    if (!parent) Tree->Root = left;
    else if (parent->Children[0] == e) parent->Children[0] = left;
    else parent->Children[1] = left;
    rb_set_parent_only(left, parent);

    e->Children[0] = left->Children[1];
    if (e->Children[0]) rb_set_parent_only(e->Children[0], e);
    left->Children[1] = e;
    rb_set_parent_only(e, left);
}

static void rb_flip_color(RTL_BALANCED_NODE *e)
{
    rb_set_red(e, !rb_is_red(e));
    if (e->Children[0]) rb_set_red(e->Children[0], !rb_is_red(e->Children[0]));
    if (e->Children[1]) rb_set_red(e->Children[1], !rb_is_red(e->Children[1]));
}

EXPORT void RtlRbInsertNodeEx(RTL_RB_TREE *Tree, RTL_BALANCED_NODE *Parent,
                              BOOLEAN RightChild, RTL_BALANCED_NODE *Node)
{
    RTL_BALANCED_NODE *x;

    if (!Tree || !Node) return;

    Node->Children[0] = NULL;
    Node->Children[1] = NULL;
    Node->DUMMYUNIONNAME2.ParentValue = (ULONG_PTR)Parent | 1u; /* red */

    if (!Parent) {
        Tree->Root = Node;
        Tree->Min = Node;
    } else {
        Parent->Children[RightChild ? 1 : 0] = Node;
        if (Parent == Tree->Min && !RightChild) Tree->Min = Node;
        if (!Tree->Min) Tree->Min = Node;
    }

    x = Node;
    while (rb_is_red(rb_parent(x))) {
        RTL_BALANCED_NODE *p = rb_parent(x);
        RTL_BALANCED_NODE *g = rb_parent(p);
        if (!g) break;
        if (p == g->Children[0]) {
            RTL_BALANCED_NODE *uncle = g->Children[1];
            if (rb_is_red(uncle)) {
                rb_set_red(p, 0);
                rb_set_red(uncle, 0);
                rb_set_red(g, 1);
                x = g;
            } else {
                if (x == p->Children[1]) {
                    x = p;
                    rb_rotate_left(Tree, x);
                    p = rb_parent(x);
                    g = rb_parent(p);
                }
                rb_set_red(p, 0);
                rb_set_red(g, 1);
                rb_rotate_right(Tree, g);
            }
        } else {
            RTL_BALANCED_NODE *uncle = g->Children[0];
            if (rb_is_red(uncle)) {
                rb_set_red(p, 0);
                rb_set_red(uncle, 0);
                rb_set_red(g, 1);
                x = g;
            } else {
                if (x == p->Children[0]) {
                    x = p;
                    rb_rotate_right(Tree, x);
                    p = rb_parent(x);
                    g = rb_parent(p);
                }
                rb_set_red(p, 0);
                rb_set_red(g, 1);
                rb_rotate_left(Tree, g);
            }
        }
    }
    rb_set_red(Tree->Root, 0);
}

EXPORT void RtlRbRemoveNode(RTL_RB_TREE *Tree, RTL_BALANCED_NODE *Node)
{
    RTL_BALANCED_NODE *iter, *child, *parent, *w;
    int need_fixup;

    if (!Tree || !Node) return;

    if (Node->Children[1] && Node->Children[0])
        for (iter = Node->Children[1]; iter->Children[0]; iter = iter->Children[0]);
    else
        iter = Node;

    child = iter->Children[0] ? iter->Children[0] : iter->Children[1];
    parent = rb_parent(iter);

    if (!parent) Tree->Root = child;
    else if (parent->Children[0] == iter) parent->Children[0] = child;
    else parent->Children[1] = child;
    if (child) rb_set_parent_only(child, parent);

    need_fixup = !rb_is_red(iter);

    if (Node != iter) {
        /* Splice the successor into Node's old position. */
        *iter = *Node;
        if (!rb_parent(iter)) Tree->Root = iter;
        else if (rb_parent(iter)->Children[0] == Node) rb_parent(iter)->Children[0] = iter;
        else rb_parent(iter)->Children[1] = iter;
        if (iter->Children[1]) rb_set_parent_only(iter->Children[1], iter);
        if (iter->Children[0]) rb_set_parent_only(iter->Children[0], iter);
        if (parent == Node) parent = iter;
    }

    if (need_fixup) {
        while (parent && !rb_is_red(child)) {
            if (child == parent->Children[0]) {
                w = parent->Children[1];
                if (rb_is_red(w)) {
                    rb_set_red(w, 0);
                    rb_set_red(parent, 1);
                    rb_rotate_left(Tree, parent);
                    w = parent->Children[1];
                }
                if (!w) { child = parent; parent = rb_parent(child); continue; }
                if (rb_is_red(w->Children[0]) || rb_is_red(w->Children[1])) {
                    if (!rb_is_red(w->Children[1])) {
                        if (w->Children[0]) rb_set_red(w->Children[0], 0);
                        rb_set_red(w, 1);
                        rb_rotate_right(Tree, w);
                        w = parent->Children[1];
                    }
                    rb_set_color_from(w, parent);
                    rb_set_red(parent, 0);
                    if (w->Children[1]) rb_set_red(w->Children[1], 0);
                    rb_rotate_left(Tree, parent);
                    child = NULL;
                    break;
                }
            } else {
                w = parent->Children[0];
                if (rb_is_red(w)) {
                    rb_set_red(w, 0);
                    rb_set_red(parent, 1);
                    rb_rotate_right(Tree, parent);
                    w = parent->Children[0];
                }
                if (!w) { child = parent; parent = rb_parent(child); continue; }
                if (rb_is_red(w->Children[0]) || rb_is_red(w->Children[1])) {
                    if (!rb_is_red(w->Children[0])) {
                        if (w->Children[1]) rb_set_red(w->Children[1], 0);
                        rb_set_red(w, 1);
                        rb_rotate_left(Tree, w);
                        w = parent->Children[0];
                    }
                    rb_set_color_from(w, parent);
                    rb_set_red(parent, 0);
                    if (w->Children[0]) rb_set_red(w->Children[0], 0);
                    rb_rotate_right(Tree, parent);
                    child = NULL;
                    break;
                }
            }
            rb_set_red(w, 1);
            child = parent;
            parent = rb_parent(child);
        }
        if (child) rb_set_red(child, 0);
    }
    if (Tree->Root) rb_set_red(Tree->Root, 0);

    /* Recompute Min (leftmost) — O(log n), always exact. */
    Tree->Min = Tree->Root;
    while (Tree->Min && Tree->Min->Children[0]) Tree->Min = Tree->Min->Children[0];

    Node->Children[0] = NULL;
    Node->Children[1] = NULL;
    Node->DUMMYUNIONNAME2.ParentValue = 0;
}

/* Replace OldNode in place with NewNode (Wine rb_replace semantics). */
EXPORT void RtlRbReplaceNode(RTL_RB_TREE *Tree, RTL_BALANCED_NODE *OldNode,
                             RTL_BALANCED_NODE *NewNode)
{
    RTL_BALANCED_NODE *parent;
    if (!Tree || !OldNode || !NewNode || OldNode == NewNode) return;
    parent = rb_parent(OldNode);
    if (!parent) Tree->Root = NewNode;
    else if (parent->Children[0] == OldNode) parent->Children[0] = NewNode;
    else parent->Children[1] = NewNode;

    NewNode->DUMMYUNIONNAME2.ParentValue =
        (u64)parent | (rb_pv(OldNode) & RTL_BALANCED_NODE_RESERVED_PARENT_MASK);
    NewNode->Children[0] = OldNode->Children[0];
    NewNode->Children[1] = OldNode->Children[1];
    if (NewNode->Children[0]) rb_set_parent_only(NewNode->Children[0], NewNode);
    if (NewNode->Children[1]) rb_set_parent_only(NewNode->Children[1], NewNode);
    if (Tree->Min == OldNode) Tree->Min = NewNode;

    OldNode->Children[0] = NULL;
    OldNode->Children[1] = NULL;
    OldNode->DUMMYUNIONNAME2.ParentValue = 0;
}
