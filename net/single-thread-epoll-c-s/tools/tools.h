#ifndef TOOLS_H
#define TOOLS_H

#include <unistd.h>
#include <stdio.h>

/* 颜色 */
#define COLOR_RESET   "\033[0m"
#define COLOR_RED     "\033[31m"
#define COLOR_GREEN   "\033[32m"
#define COLOR_YELLOW  "\033[33m"
#define COLOR_DIM     "\033[2m"

/* 缓冲区大小 */
#define BUF_SIZE 16

/* 关闭文件描述符 */
#define CLOSE(fd, tag) \
    do {if (close(fd) != 0) {perror(tag);}} while (0)


void print_sock_name(int fd, const char* tag);
void print_peer_name(int fd, const char* tag);

int get_int(const char* arg, int* num);

int set_fd_unblock(int fd);

ssize_t write_ignore_sig(int __fd, const void *__buf, size_t __n);
ssize_t recv_ignore_sig(int __fd, void *__buf, size_t __n, int __flags);

#endif
