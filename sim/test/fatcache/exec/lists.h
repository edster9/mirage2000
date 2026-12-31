#pragma once
#include <exec/types.h>
struct Node { struct Node *ln_Succ, *ln_Pred; };
struct MinNode { struct MinNode *mln_Succ, *mln_Pred; };
struct List { struct Node *lh_Head, *lh_Tail, *lh_TailPred; };
struct MinList { struct MinNode *mlh_Head, *mlh_Tail, *mlh_TailPred; };
static inline void NewList(struct List* l) { l->lh_Head = (struct Node*)&l->lh_Tail; l->lh_Tail = 0; l->lh_TailPred = (struct Node*)&l->lh_Head; }
static inline void AddHead(struct List* l, struct Node* n) { n->ln_Succ = l->lh_Head; n->ln_Pred = (struct Node*)&l->lh_Head; l->lh_Head->ln_Pred = n; l->lh_Head = n; }
static inline void AddTail(struct List* l, struct Node* n) { n->ln_Succ = (struct Node*)&l->lh_Tail; n->ln_Pred = l->lh_TailPred; l->lh_TailPred->ln_Succ = n; l->lh_TailPred = n; }
static inline void Remove(struct Node* n) { n->ln_Pred->ln_Succ = n->ln_Succ; n->ln_Succ->ln_Pred = n->ln_Pred; n->ln_Succ = n->ln_Pred = 0; /* (twice: a crash) */ }
static inline struct Node* RemHead(struct List* l) { struct Node* n = l->lh_Head; if (!n->ln_Succ) return 0; Remove(n); return n; }
#define GetHead(l) (((struct List*)(l))->lh_Head->ln_Succ ? ((struct List*)(l))->lh_Head : (struct Node*)0)
#define ForeachNode(l, n) for (n = (void*)((struct List*)(l))->lh_Head; ((struct Node*)n)->ln_Succ; n = (void*)((struct Node*)n)->ln_Succ)
