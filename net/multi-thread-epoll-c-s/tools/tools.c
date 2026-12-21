#include <tools.h>

#include <sys/socket.h>
#include <arpa/inet.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdbool.h>

/* 打印本地地址信息 */
void print_sock_name(int fd, const char* tag) {
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    if (getsockname(fd, (struct sockaddr*)&addr, &addr_len) == -1) {
        dprintf(STDERR_FILENO, "[%s]: UNKNOWN\n", tag);
        errno = 0;
        return;
    }
    
    char ip[INET_ADDRSTRLEN];
    if (inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip)) == NULL) {
        dprintf(STDERR_FILENO, "[%s]: UNKNOWN\n", tag);
        errno = 0;
        return;
    }
    
    int port = ntohs(addr.sin_port);
    
    dprintf(STDOUT_FILENO, "[%s] IP: %s PORT: %d\n", tag, ip, port);
}

/* 打印对方地址信息 */
void print_peer_name(int fd, const char* tag) {
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    if (getpeername(fd, (struct sockaddr*)&addr, &addr_len) == -1) {
        dprintf(STDERR_FILENO, "[%s]: UNKNOWN\n", tag);
        errno = 0;
        return;
    }
    
    char ip[INET_ADDRSTRLEN];
    if (inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip)) == NULL) {
        dprintf(STDERR_FILENO, "[%s]: UNKNOWN\n", tag);
        errno = 0;
        return;
    }
    
    int port = ntohs(addr.sin_port);
    
    dprintf(STDOUT_FILENO, "[%s] IP: %s PORT: %d\n", tag, ip, port);
}

/**
 * 获取数字
 * 
 * @return 若失败返回 `-1`
 */
int get_int(const char* arg, int* num) {
    char* end_ptr = NULL;
    errno = 0;
    long tmp_num = strtol(arg, &end_ptr, 10);
    if (errno != 0) {
        return -1;
    }

    if (*end_ptr != '\0') {
        return -1;
    }

    if (tmp_num > INT_MAX || tmp_num < INT_MIN) {
        return -1;
    }

    *num = tmp_num;

    return 0;
}

/**
 * 设置文件描述符为非阻塞
 * 
 * @return 设置失败返回 `-1`
 */
int set_fd_unblock(int fd) {
    int old = fcntl(fd, F_GETFL);
    if (old == -1) {
        perror("fcntl<set fd to unblock>");
        return -1;
    }
    if (fcntl(fd, F_SETFL, old | O_NONBLOCK) == -1) {
        perror("fcntl<set fd to unblock>");
        return -1;
    }

    return 0;
}

/* 自动重启的 `write` */
ssize_t write_ignore_sig(int __fd, const void *__buf, size_t __n) {
    while (true) {
        ssize_t l = write(__fd, __buf, __n);
        if (l >= 0) {
            return l;
        } else {
            if (errno == EINTR) {
                continue;
            } else {
                return -1;
            }
        }
    }
}

/* 自动重启的 `recv` */
ssize_t recv_ignore_sig(int __fd, void *__buf, size_t __n, int __flags) {
    while (true) {
        ssize_t l = recv(__fd, __buf, __n, __flags);
        if (l >= 0) {
            return l;
        } else {
            if (errno == EINTR) {
                continue;
            } else {
                return -1;
            }
        }
    }
}