#include <tools.h>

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
#include <sys/resource.h>


/* 是否正在运行 (若终止信号 `SIGINT/SIGQUIT` 来临, 则该值变为 `false` ) */
static volatile sig_atomic_t running = true;

/* 最大客户端接入数目 */
#define MAX_CLIENT_NUM 1024

/* 最大事件数目 */
#define MAX_EVENT 1024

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

    /* 设置 `可以使用 TIME_WAIT 的端口` */
    int reuse = 1;
    if (setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) != 0) {
        perror("setsocketopt<SO_REUSEADDR>");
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

    dprintf(STDOUT_FILENO, COLOR_YELLOW);
    print_sock_name(listen_sock, "LISTEN");
    dprintf(STDOUT_FILENO, COLOR_RESET);
    
clean: 
    if (listen_sock != -1 && !ok) {         // `!ok` 条件代表只有出错才close
        CLOSE(listen_sock, "close<listen sock>");
    }

    if (ok) return listen_sock;
    else return -1;
}

/* 每个 I/O worker 进程至少局部的内容 */
struct worker_t {
    bool* clients;      // 客户fd的映射数组
    size_t* clients_s;  // 当前客户总数
    int pfd;            // 管道的读端
    pthread_mutex_t* lock_client_num;   // 用于保护客户数目的锁 
};

/* 关闭连接并修改映射数组对应的值 */
void clients_close(struct worker_t* wt, int fd) {
    pthread_mutex_lock(wt->lock_client_num);   
    wt->clients[fd] = 0;
    CLOSE(fd, "close<client>");
    (*(wt->clients_s))--;
    pthread_mutex_unlock(wt->lock_client_num);
}

/* 增加连接并修改映射数组对应的值 */
void clients_add(struct worker_t* wt, int fd) {
    pthread_mutex_lock(wt->lock_client_num);   
    wt->clients[fd] = 1;
    (*(wt->clients_s))++;
    pthread_mutex_unlock(wt->lock_client_num);
}

/* 处理新来的客户 */
void handle_new_client(struct worker_t* wt, int epfd) {
    int pipefd = wt->pfd;

    while (running) {
        int client_sock = -1;
        if (read_ignore_sig(pipefd, &client_sock, sizeof(client_sock)) == -1) {
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                perror("read<pipefd>");   
            }
            break;
        }

        if (set_fd_unblock(client_sock) == -1) {
            clients_close(wt, client_sock);
            continue; // 不可以因为一个出错, 其他的就不处理
        }
        
        struct epoll_event ev;
        ev.events = EPOLLIN | EPOLLET;
        ev.data.fd = client_sock;
        
        if (epoll_ctl(epfd, EPOLL_CTL_ADD, client_sock, &ev) == -1) {
            perror("epoll_ctl<add new client sock>");
            clients_close(wt, client_sock);
            continue;
        }

        dprintf(STDOUT_FILENO, COLOR_GREEN);
        print_peer_name(client_sock, "LOGIN");
        dprintf(STDOUT_FILENO, COLOR_RESET);
    }
}

/* 处理与客户断开连接 */
void handle_rm_client(struct worker_t* wt, int epfd, int client_fd) {
    dprintf(STDOUT_FILENO, COLOR_RED);
    print_peer_name(client_fd, "LOGOUT");
    dprintf(STDOUT_FILENO, COLOR_RESET);
    
    if (epoll_ctl(epfd, EPOLL_CTL_DEL, client_fd, NULL) == -1) {
        perror("epoll_ctl<remove old client sock>");
    }

    clients_close(wt, client_fd);
}

/* 处理客户发来的消息 */
void handle_client_msg(struct worker_t* wt, int epfd, int client_fd) {
    char buf[BUF_SIZE];
    memset(buf, 0, sizeof(buf));

    while (running) {
        int l = read(client_fd, buf, BUF_SIZE - 1);
        if (l == -1) {
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                perror("read<client msg>");
            }
            break;
        } else if (l == 0) {
            handle_rm_client(wt, epfd, client_fd);
            break;
        } else {
            dprintf(STDOUT_FILENO, COLOR_DIM);
            print_peer_name(client_fd, "SEND");
            dprintf(STDOUT_FILENO, COLOR_RESET);

            buf[l] = '\0';
            dprintf(STDOUT_FILENO, "%s", buf);

            while (buf[l - 1] != '\0') {
                l = read_ignore_sig(client_fd, buf, BUF_SIZE - 1);

                if (l == 0) break;  // 客户端还没发送 `\0` 就退出了, 这种情况此处无法处理, 交由上层处理

                if (l == -1) {
                    if (errno != EAGAIN && errno != EWOULDBLOCK) {
                        perror("\nread<client msg>");
                        break;
                    }
                    dprintf(STDOUT_FILENO, " ..."); /* 网络延迟问题, 该标志代表消息未完 */
                    break;
                }

                buf[l] = '\0';
                dprintf(STDOUT_FILENO, "%s", buf);
            }
            dprintf(STDOUT_FILENO, "\n");
        }
    }
}

/* I/O worker 线程主体 */
void* worker(void* arg) {
    struct worker_t* wt = arg;
    int pipefd = wt->pfd;

    int epfd = -1;
    epfd = epoll_create(MAX_EVENT);
    if (epfd == -1) {
        perror("epoll_create");
        goto clean;
    }

    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));

    ev.events = EPOLLIN | EPOLLET;
    ev.data.fd = pipefd;

    if (epoll_ctl(epfd, EPOLL_CTL_ADD, pipefd, &ev) == -1) {
        perror("epoll_ctl<add pipe fd>");
        goto clean;
    }

    struct epoll_event events[MAX_EVENT];

    while (running) {
        int active_cnt = epoll_wait(epfd, events, MAX_EVENT, 500);
        if (active_cnt == -1) {
            if (errno == EINTR) {
                continue;
            }
            perror("epoll_wait");
            goto clean;
        } else {
            for (int i = 0; i < active_cnt; i++) {
                int active_fd = events[i].data.fd;
                if (active_fd == pipefd) {
                    handle_new_client(wt, epfd);
                } else if (events[i].events & EPOLLIN) {
                    handle_client_msg(wt, epfd, active_fd);
                }
            }
        }
    }

clean: 
    if (epfd != -1) {
        CLOSE(epfd, "close<epfd>");
    }

    return NULL;
}

int main(int argc, char* argv[])
{
    int backlog = 10;
    int thread_num = sysconf(_SC_NPROCESSORS_ONLN);
    if (thread_num == -1) {
        perror("sysconf<_SC_NPROCESSORS_ONLN>");
        exit(1);
    }

    struct rlimit rl;
    if (getrlimit(RLIMIT_NOFILE, &rl) == -1) {
        perror("getrlimit<RLIMIT_NOFILE>");
        exit(1);
    }

    struct sigaction act;
    memset(&act, 0, sizeof(act));
    act.sa_handler = sig_handle;
    
    if (sigaction(SIGINT, &act, NULL) == -1) {
        perror("sigaction<SIGINT>");
        exit(1);
    }
    
    if (sigaction(SIGQUIT, &act, NULL) == -1) {
        perror("sigaction<SIGQUIT>");
        exit(1);
    }

    struct sockaddr_in listen_addr;
    memset(&listen_addr, 0, sizeof(listen_addr));
    
    if (parse_cmd_to_addr(argc, argv, &listen_addr, &backlog, &thread_num) == -1) {
        exit(1);
    }

    int ok = true;
    int diff = 3 + thread_num * 2 + 1;

    int listen_sock = -1;
    bool* clients = NULL;
    int suc_pipe_num = 0;
    int pipefds[thread_num][2]; // 用于通知有新的连接需要放在这个线程
    int suc_thread_num = 0;
    pthread_t tids[thread_num]; // 每个线程的TID
    struct worker_t wts[thread_num];    // 每个线程必备数据
    size_t client_s = 0;    // 当前客户数目
    bool valid_lock_clients_num = false;
    pthread_mutex_t lock_clients_num;

    
    
    if (pthread_mutex_init(&lock_clients_num, NULL) != 0) {
        dprintf(STDERR_FILENO, "pthread_mutex_init failed\n");
        ok = false;
        goto clean;
    }
    valid_lock_clients_num = true;

    /* 分配fd映射数组 */
    clients = calloc(rl.rlim_cur, sizeof(bool));
    if (clients == NULL) {
        dprintf(STDERR_FILENO, "alloc failed\n");
        ok = false;
        goto clean;
    }
    
    listen_sock = listen_port(&listen_addr, backlog);
    if (listen_sock == -1) {
        ok = false;
        goto clean;
    }
    
    for (int i = 0; i < thread_num; i++, suc_pipe_num++) {
        if (pipe(pipefds[i]) == -1) {
            perror("pipe");
            ok = false;
            goto clean;
        }
    }

    for (int i = 0; i < thread_num; i++) {
        if (set_fd_unblock(pipefds[i][0]) == -1) {
            ok = false;
            goto clean;
        }
    }

    for (int i = 0; i < thread_num; i++) {
        wts[i] = (struct worker_t) {
            .clients = clients,
            .clients_s = &client_s,
            .pfd = pipefds[i][0],
            .lock_client_num = &lock_clients_num
        };
    }


    for (int i = 0; i < thread_num; i++, suc_thread_num++) {
        if (pthread_create(tids + i, NULL, worker, wts + i) != 0) {
            dprintf(STDERR_FILENO, "create thread faile [%d]\n", i);
            running = false; //  出错, 通知已创建线程结束
            ok = false;
            goto clean;
        }
    }


    while (running) {
        int client_sock = accept(listen_sock, NULL, 0);

        
        if (client_sock == -1) {
            if (errno != EINTR) {
                perror("accept");
            }
            continue;
        }

        if (client_s >= MAX_CLIENT_NUM) {
            dprintf(STDERR_FILENO, "Up to MAX_CLIENT_NUM\n");
            CLOSE(client_sock, "close<new client>");
            continue;
        }
        
        int target_thread = client_sock % thread_num;

        clients_add(wts + target_thread, client_sock);

        if (write(pipefds[target_thread][1], &client_sock, sizeof(client_sock)) == -1) {
            perror("write client sock to thread");
            clients_close(wts + target_thread, client_sock);
        }
    }


clean:
    if (listen_sock != -1) {
        CLOSE(listen_sock, "close<listen sock>");
    }
    
    for (int i = 0; i < suc_thread_num; i++) {
        pthread_join(tids[i], NULL);
    }

    if (valid_lock_clients_num) {
        pthread_mutex_destroy(&lock_clients_num);
    }

    for (int i = 0; i < suc_pipe_num; i++) {
        CLOSE(pipefds[i][0], "close<pipe out>");
        CLOSE(pipefds[i][1], "close<pipe in>");
    }

    if (clients != NULL) {
        for (int i = 0; i < MAX_CLIENT_NUM; i++) {
            if (clients[i]) {
                CLOSE(i + diff, "close<client>");
            }
        }
    }

    free(clients);

    if (ok) exit(0);
    else exit(1);
}