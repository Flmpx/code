#include <clist.h>
#include <tools.h>

/* 初始化链表  */
void clist_init(clist* list) {
    list->head = NULL;  
    list->size = 0; 
}

/* 获取链表大小 */
size_t clist_size(clist* list) {
    return list->size;
}

/* 创建一个新节点 */
clist_node* clist_node_new(int fd) {
    clist_node* new_node = malloc(sizeof(clist_node));
    if (new_node == NULL) {
        return NULL;
    }
    new_node->fd = fd;
    new_node->next = NULL;
    new_node->prev = NULL;

    return new_node;
}

/* 添加节点  */
void clist_add(clist* list, clist_node* node) {
    node->next = list->head;
    node->prev = NULL;

    if (list->head != NULL) {
        list->head->prev = node;
    }

    list->head = node;
    list->size++;
}

/* 删除节点 */
void clist_del(clist* list, clist_node* node) {
    if (node->prev != NULL) {
        node->prev->next = node->next;
    }
    if (node->next != NULL) {
        node->next->prev = node->prev;
    }

    if (list->head == node) {
        list->head = list->head->next;
    }

    CLOSE(node->fd, "close<client>");
    free(node);
    list->size--;
}

/* 释放链表 */
void clist_free(clist* list) {
    clist_node* it = list->head;
    while (it != NULL) {
        CLOSE(it->fd, "close<client>");
        clist_node* tmp = it;
        it = it->next;
        free(tmp);
    }
}