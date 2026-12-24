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
#include <pthread.h>


/* 是否正在运行 (若终止信号 `SIGINT/SIGQUIT` 来临, 则该值变为 `false` ) */
static volatile sig_atomic_t running = true;

/* 最大客户端接入数目 */
#define MAX_CLIENT_NUM 1024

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
    dprintf(fd, "              [-t <thread num>] -- The Number of Thread\n");
}


/**
 * 解析命令行内容存储至 `addr 地址` 和 `backlog` 中
 * 
 * @return 错误返回 `-1`, 无事发生返回 `0`
 */
int parse_cmd_to_addr(int argc, char* argv[], struct sockaddr_in* addr, int* backlog, int* thread_num) {
    const char* ip_s = NULL;
    int port = 0;

    /* 解析 i (ip) p (port) b (backlog) */
    int opt;
    while ((opt = getopt(argc, argv, ":b:i:p:t:")) != -1) {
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

            case 't': {
                if (get_int(optarg, thread_num) || *thread_num < 1) {
                    dprintf(STDOUT_FILENO, "[%s] isn't a valid thread num\n", optarg);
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

    /* 设置 `可以使用 TIME_WAIT 的端口` 和 `端口复用` */
    int reuse = 1;
    if (setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) != 0) {
        perror("setsocketopt<SO_REUSEADDR>");
        ok = false;
        goto clean;
    }
    if (setsockopt(listen_sock, SOL_SOCKET, SO_REUSEPORT, &reuse, sizeof(reuse)) != 0) {
        perror("setsocketopt<SO_REUSEPORT>");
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
int accept_new_client(int listen_fd, int epfd, clist* clients, pthread_mutex_t* lock_list) {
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

        /* 插入链表并打印信息以及其他操作 */
        if (pthread_mutex_lock(lock_list) != 0) {
            dprintf(STDOUT_FILENO, "pthread_mutex_lock<add new client | TID-%lld>: unkown error\n", (long long)pthread_self());
            ok = false;
            goto clean;
        }

        /* 如果长度过大, 则拒绝 */
        if (clist_size(clients) >= MAX_CLIENT_NUM) {
            CLOSE(client_sock, "close<overflow new client>");
            pthread_mutex_unlock(lock_list);
            continue;
        }

        clist_node* new_client_node = clist_node_new(client_sock);
        if (new_client_node == NULL) {
            pthread_mutex_unlock(lock_list);
            ok = false;
            goto clean;
        }

        clist_add(clients, new_client_node);

        dprintf(STDOUT_FILENO, COLOR_GREEN);
        print_peer_name(client_sock, "LOGIN");
        dprintf(STDOUT_FILENO, COLOR_RESET);

        pthread_mutex_unlock(lock_list);
        
        if (set_fd_unblock(client_sock) == -1) {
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
int remove_old_client(clist_node* node, int epfd, clist* clients, pthread_mutex_t* lock_list) {
    int client_fd = node->fd;

    /* 打印信息并移除链表节点 */
    if (pthread_mutex_lock(lock_list) != 0) {
        dprintf(STDOUT_FILENO, "pthread_mutex_lock<remove old client | TID-%lld>: unkown error\n", (long long)pthread_self());
        return -1;
    }

    dprintf(STDOUT_FILENO, COLOR_RED);
    print_peer_name(client_fd, "LOGOUT");
    dprintf(STDOUT_FILENO, COLOR_RESET);
    
    if (epoll_ctl(epfd, EPOLL_CTL_DEL, client_fd, NULL) == -1) {
        perror("epoll_ctl<remove old client sock>");
        pthread_mutex_unlock(lock_list);
        return -1;
    }

    clist_del(clients, node);

    pthread_mutex_unlock(lock_list);

    return 0;
}

/**
 * 处理客户发来的信息
 * 
 * @return 失败返回 `-1`
 */
int handle_client_msg(struct epoll_event* ev, int epfd, clist* clients, pthread_mutex_t* lock_list) {
    char buf[BUF_SIZE];
    memset(buf, 0, sizeof(buf));

    int client_fd = ((clist_node*)(ev->data.ptr))->fd;
    
    while (true) {
        int l = recv_ignore_sig(client_fd, buf, BUF_SIZE - 1, 0);

        if (l == -1) {
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                perror("recv<client msg>");
                return -1;
            } else {
                break;
            }

        } else if (l == 0) {
            if (remove_old_client(ev->data.ptr, epfd, clients, lock_list) == -1) {
                return -1;
            }
            break;
        } else {

            /* 打印发送的消息 */
            if (pthread_mutex_lock(lock_list) != 0) {
                dprintf(STDOUT_FILENO, "pthread_mutex_lock<print send msg | ID-%lld>: unkown error\n", (long long)pthread_self());
                return -1;
            }

            dprintf(STDOUT_FILENO, COLOR_DIM);
            print_peer_name(client_fd, "SEND");
            dprintf(STDOUT_FILENO, COLOR_RESET);

            buf[l] = '\0';
            dprintf(STDOUT_FILENO, "%s", buf);

            while (buf[l - 1] != '\0') {
                l = recv_ignore_sig(client_fd, buf, BUF_SIZE - 1, 0);

                if (l == 0) break;  // 客户端还没发送 `\0` 就退出了, 这种情况此处无法处理

                if (l == -1) {
                    /* 未到达字段结尾, 必须重试 */
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        continue;
                    }
                    perror("recv<client msg>");
                    pthread_mutex_unlock(lock_list);
                    return -1;
                }
                
                buf[l] = '\0';
                dprintf(STDOUT_FILENO, "%s", buf);
            }
            dprintf(STDOUT_FILENO, "\n");

            pthread_mutex_unlock(lock_list);
        }
    }

    return 0;
}

/* 最大事件数目 */
#define MAX_EVENT 1024

/* 监听并显示事件 */
int chat(int listen_sock, clist* clients, pthread_mutex_t* lock_list) {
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
                    if (accept_new_client(listen_sock, epfd, clients, lock_list) == -1) {
                        ok = false;
                        goto clean;
                    }
                } else if (events[i].events & EPOLLIN) {
                    if (handle_client_msg(&events[i], epfd, clients, lock_list) == -1) {
                        ok = false;
                        goto clean;
                    }
                }
            }

        }
    }

clean:
    CLOSE(epfd, "close<epfd>");

    if (ok) return 0;
    else return -1;
}




/* 传入每个线程的基础信息 */
struct base_info {
    struct sockaddr_in* addr;
    int backlog;
    clist* clients;
    pthread_mutex_t* lock_list;
};

void* thread_handle(void* arg) {

    struct base_info* info = arg;

    /* 获取数据 */
    struct sockaddr_in* listen_addr = info->addr;
    int backlog = info->backlog;
    clist* clients = info->clients;
    pthread_mutex_t* lock_list = info->lock_list;

    bool ok = true;

    int listen_sock = listen_port(listen_addr, backlog);
    if (listen_sock == -1) {
        ok = false;
        goto clean;
    }


    if (set_fd_unblock(listen_sock) == -1) {
        ok = false;
        goto clean;
    }


    /* 打印监听信息 */
    if (pthread_mutex_lock(lock_list) != 0) {
        dprintf(STDOUT_FILENO, "pthread_mutex_lock<print listen msg | ID-%lld>: unkown error\n", (long long)pthread_self());
        ok = false;
        goto clean;
    }

    dprintf(STDOUT_FILENO, COLOR_YELLOW);
    print_sock_name(listen_sock, "LISTEN");
    dprintf(STDOUT_FILENO, COLOR_RESET);

    pthread_mutex_unlock(lock_list);

    if (chat(listen_sock, clients, lock_list) == -1) {
        ok = false;
        goto clean;
    }
    
clean: 
    if (listen_sock != -1) {
        CLOSE(listen_sock, "close<listen sock>");
    }

    if (!ok) running = false; // 意外情况, 通知其他线程结束 

    return NULL;
}


int main(int argc, char* argv[])
{
    int backlog = 10;
    int thread_num = sysconf(_SC_NPROCESSORS_ONLN);
    if (thread_num == -1) {
        perror("sysconf<_SC_NPROCESSORS_ONLN>");
        exit(EXIT_FAILURE);
    }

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
    
    if (parse_cmd_to_addr(argc, argv, &listen_addr, &backlog, &thread_num) == -1) {
        exit(EXIT_FAILURE);
    }

    pthread_mutex_t lock_list;
    int ret = pthread_mutex_init(&lock_list, NULL);
    if (ret != 0) {
        dprintf(STDERR_FILENO, "pthread_mutex_init: unkown error\n");
        exit(EXIT_FAILURE);
    }

    clist clients;
    clist_init(&clients);


    struct base_info info = {
        .addr = &listen_addr,
        .backlog = backlog,
        .clients = &clients,
        .lock_list = &lock_list
    };

    pthread_t tids[thread_num];


    int suc_thread_num = 0;
    for (int i = 0; i < thread_num; i++, suc_thread_num++) {
        if (pthread_create(tids + i, NULL, thread_handle, &info) != 0) {
            running = false; //  出错, 通知已创建线程结束
            break;
        }
    }

    for (int i = 0; i < suc_thread_num; i++) {
        pthread_join(tids[i], NULL);
    }

    clist_free(&clients);
    pthread_mutex_destroy(&lock_list);

    return 0;
}