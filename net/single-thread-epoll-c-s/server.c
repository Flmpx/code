#include <tools.h>
#include <clist.h>

#include <sys/epoll.h>
#include <string.h>
#include <getopt.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <unistd.h>
#include <stdbool.h>
#include <fcntl.h>
#include <signal.h>


/* 是否正在运行 (若终止信号 `SIGINT/SIGQUIT` 来临, 则该值变为 `false` ) */
static volatile sig_atomic_t running = true;

/* 最大客户端接入数目 */
#define MAX_CLIENT_NUM 2048

/* 信号处理函数 */
void sig_handle(int sig) {
    running = false;
}

/* 打印帮助信息 */
void cmd_help(int fd) {
    dprintf(fd, "Usage: server [-i <ip>] [-p <port>] [-b <backlog>]\n");
    dprintf(fd, "              [-i <ip>] -- The Server IP(only ipv4)\n");
    dprintf(fd, "              [-p <port>] -- The Server Listening Port\n");
    dprintf(fd, "              [-b <backlog>] -- Backlog\n");
}


/**
 * 解析命令行内容存储至 `addr 地址` 和 `backlog` 中
 * 
 * @return 错误返回 `-1`, 无事发生返回 `0`
 */
int parse_cmd_to_addr(int argc, char* argv[], struct sockaddr_in* addr, int* backlog) {
    const char* ip_s = NULL;
    int port = 0;

    /* 解析 i (ip) p (port) b (backlog) */
    int opt;
    while ((opt = getopt(argc, argv, ":b:i:p:")) != -1) {
        switch (opt) {
            case 'b': {
                if (get_int(optarg, backlog) != 0 || *backlog <= 0) {
                    dprintf(STDERR_FILENO, "[%s] isn't a valid backlog\n", optarg);
                    return -1;
                }
                break;
            }
    
            case 'i': ip_s = optarg; break;
            
            case 'p': {
                if (get_int(optarg, &port) != 0 || port < 0) {
                    dprintf(STDERR_FILENO, "[%s] isn't a valid port\n", optarg);
                    return -1;
                }
                break;
            }
            
            case '?': {
                dprintf(STDERR_FILENO, "Unknown option [%c]\n", optopt);
                cmd_help(STDERR_FILENO);
                return -1;
            }
    
            case ':': {
                dprintf(STDERR_FILENO, "[-%c] missing argument\n", optopt);
                cmd_help(STDERR_FILENO);
                return -1;
            }
        }
    }
    
    if (optind < argc) {
        dprintf(STDERR_FILENO, "Unknown argument [%s]\n", argv[optind]);
        cmd_help(STDERR_FILENO);
        return -1;
    }
    
    if (ip_s == NULL) {
        dprintf(STDERR_FILENO, "Miss option [-i <ip>]\n");
        cmd_help(STDERR_FILENO);
        return -1;
    }

    memset(addr, 0, sizeof(*addr));
    
    addr->sin_family = AF_INET;
    addr->sin_port = htons(port);
    int ret = inet_pton(AF_INET, ip_s, &(addr->sin_addr));
    if (ret != 1) {
        if (ret == 0) {
            dprintf(STDERR_FILENO, "[%s] isn't a valid ip\n", ip_s);
        }
        perror("inet_pton");
        return -1;
    }

    return 0;
}


/**
 * 监听指定端口并返回 `监听socket` 的文件描述符
 * 
 * @return 错误返回 `-1`
 */
int listen_port(const struct sockaddr_in* listen_addr, int backlog) {
    bool ok = true;

    int listen_sock = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_sock == -1) {
        perror("socket<listen sock>");
        ok = false;
        goto clean;
    }
    
    if (bind(listen_sock, (struct sockaddr*)listen_addr, sizeof(*listen_addr)) != 0) {
        perror("bind<listen sock>");
        ok = false;
        goto clean;
    }
    
    if (listen(listen_sock, backlog) != 0) {
        perror("listen<listen sock>");
        ok = false;
        goto clean;
    }
    
clean: 
    if (listen_sock != -1 && !ok) {         // `!ok` 条件代表只有出错才close
        CLOSE(listen_sock, "close<listen sock>");
    }

    if (ok) return listen_sock;
    else return -1;
}

/**
 * 通过监听的socket接受新客户
 * 
 * @return 失败返回 `-1`
 */
int accept_new_client(int listen_fd, int epfd, clist* list) {
    int ok = true;
    int client_sock = -1;

    while (true) {
        client_sock = accept(listen_fd, NULL, 0);
        if (client_sock == -1) {
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                perror("accept<new client sock>");
            }
            goto clean;
        } 

        if (set_fd_unblock(client_sock) == -1) {
            ok = false;
            goto clean;
        }
        
        clist_node* new_client_node = clist_node_new(client_sock);
        if (new_client_node == NULL) {
            ok = false;
            goto clean;
        }
        
        struct epoll_event ev;
        ev.events = EPOLLIN | EPOLLET;
        ev.data.ptr = new_client_node;
        
        if (epoll_ctl(epfd, EPOLL_CTL_ADD, client_sock, &ev) == -1) {
            perror("epoll_ctl<add new client sock>");
            ok = false;
            goto clean;
        }

        clist_add(list, new_client_node);

        dprintf(STDOUT_FILENO, COLOR_GREEN);
        print_peer_name(client_sock, "LOGIN");
        dprintf(STDOUT_FILENO, COLOR_RESET);
    }


clean:
    if (client_sock != -1) {
        CLOSE(client_sock, "close<new client sock>");
    }

    if (ok) return 0;
    else return -1;
}

/**
 * 删除客户
 * 
 * @return 失败返回 `-1`
 */
int remove_old_client(clist_node* node, int epfd, clist* list) {
    int client_fd = node->fd;

    dprintf(STDOUT_FILENO, COLOR_RED);
    print_peer_name(client_fd, "LOGOUT");
    dprintf(STDOUT_FILENO, COLOR_RESET);
    
    if (epoll_ctl(epfd, EPOLL_CTL_DEL, client_fd, NULL) == -1) {
        perror("epoll_ctl<remove old client sock>");
        return -1;
    }

    clist_del(list, node);

    return 0;
}

/**
 * 处理客户发来的信息
 * 
 * @return 失败返回 `-1`
 */
int handle_client_msg(struct epoll_event* ev, int epfd, clist* list) {
    char buf[BUF_SIZE];
    memset(buf, 0, sizeof(buf));

    int client_fd = ((clist_node*)(ev->data.ptr))->fd;
    
    while (true) {
        int l = read_ignore_sig(client_fd, buf, BUF_SIZE - 1);

        if (l == -1) {
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                perror("read<client msg>");
                return -1;
            } else {
                break;
            }

        } else if (l == 0) {
            if (remove_old_client(ev->data.ptr, epfd, list) == -1) {
                return -1;
            }
            break;
        } else {
            dprintf(STDOUT_FILENO, COLOR_DIM);
            print_peer_name(client_fd, "SEND");
            dprintf(STDOUT_FILENO, COLOR_RESET);

            buf[l] = '\0';
            dprintf(STDOUT_FILENO, "%s", buf);

            while (buf[l - 1] != '\0') {
                l = read_ignore_sig(client_fd, buf, BUF_SIZE - 1);

                if (l == 0) break;  // 客户端还没发送 `\0` 就退出了, 这种情况此处无法处理

                if (l == -1) {
                    /* 未到达字段结尾, 必须重试 */
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        continue;
                    }
                    perror("read<client msg>");
                    return -1;
                }

                buf[l] = '\0';
                dprintf(STDOUT_FILENO, "%s", buf);
            }
            dprintf(STDOUT_FILENO, "\n");
        }
    }

    return 0;
}

/* 最大事件数目 */
#define MAX_EVENT 1024

/* 监听并显示事件 */
int chat(int listen_sock) {
    int ok = true;

    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));

    ev.events = EPOLLIN | EPOLLET;
    ev.data.fd = listen_sock;

    int epfd = epoll_create(MAX_EVENT);
    if (epfd == -1) {
        perror("epoll_create");
        return -1;
    }

    clist list;
    clist_init(&list);

    if (epoll_ctl(epfd, EPOLL_CTL_ADD, listen_sock, &ev) == -1) {
        perror("epoll_ctl<add listen sock>");
        ok = false;
        goto clean;
    }


    struct epoll_event events[MAX_EVENT];

    while (true) {
        int active_cnt = epoll_wait(epfd, events, MAX_EVENT, 500);
        if (active_cnt == -1) {
            if (errno == EINTR) {
                continue;
            }
            perror("epoll_wait");
            ok = false;
            goto clean;
        } else if (!running) {
            goto clean;
        } else {

            for (int i = 0; i < active_cnt; i++) {
                int active_fd = events[i].data.fd;
                if (active_fd == listen_sock) {
                    if (accept_new_client(listen_sock, epfd, &list) == -1) {
                        ok = false;
                        goto clean;
                    }
                } else if (events[i].events & EPOLLIN) {
                    if (handle_client_msg(&events[i], epfd, &list) == -1) {
                        ok = false;
                        goto clean;
                    }
                }
            }

        }
    }

clean:
    clist_free(&list);
    CLOSE(epfd, "close<epfd>");

    if (ok) return 0;
    else return -1;
}


int main(int argc, char* argv[])
{
    int backlog = 10;

    int ret = 0;
    if (signal(SIGINT, sig_handle) == SIG_ERR) {
        perror("signal<SIGINT>");
        exit(EXIT_FAILURE);
    }
    
    if (signal(SIGQUIT, sig_handle) == SIG_ERR) {
        perror("signal<SIGQUIT>");
        exit(EXIT_FAILURE);
    }

    struct sockaddr_in listen_addr;
    memset(&listen_addr, 0, sizeof(listen_addr));
    
    if (parse_cmd_to_addr(argc, argv, &listen_addr, &backlog) == -1) {
        exit(EXIT_FAILURE);
    }
    
    int listen_sock = listen_port(&listen_addr, backlog);
    if (listen_sock == -1) {
        exit(EXIT_FAILURE);
    }

    int ok = true;

    if (set_fd_unblock(listen_sock) == -1) {
        CLOSE(listen_sock, "close<listen sock>");
        exit(EXIT_FAILURE);
    }

    dprintf(STDOUT_FILENO, COLOR_YELLOW);
    print_sock_name(listen_sock, "LISTEN");
    dprintf(STDOUT_FILENO, COLOR_RESET);

    if (chat(listen_sock) == -1) {
        CLOSE(listen_sock, "close<listen sock>");
        exit(EXIT_FAILURE);
    }

    CLOSE(listen_sock, "close<listen sock>");

    return 0;
}