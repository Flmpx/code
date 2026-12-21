#ifndef CLIST_H
#define CLIST_H

#include <stdlib.h>

/* 连接的客户端的信息节点 */
typedef struct clist_node {
    struct clist_node* next;
    struct clist_node* prev;
    int fd;
} clist_node;

/* 客户端链表 */
typedef struct clist {
    clist_node* head;
    size_t size;
} clist;


size_t clist_size(clist* list);
void clist_init(clist* list);
clist_node* clist_node_new(int fd);
void clist_add(clist* list, clist_node* node);
void clist_del(clist* list, clist_node* node);
void clist_free(clist* list);

#endif