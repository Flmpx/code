#include <string.h>
#include <getopt.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <unistd.h>
#include <signal.h>
#include <stdbool.h>

static volatile sig_atomic_t running = true;

void sig_handle(int sig) {
    running = false;
}

#define BUF_SIZE 1024

#define CLOSE(fd, tag) \
    do {if (close(fd) != 0) {perror(tag);}} while (0)

void cmd_help(int fd) {
    dprintf(fd, "Usage: server [-i <ip>] [-p <port>] [-b <backlog>]\n");
    dprintf(fd, "              [-i <ip>] -- The Server IP(only ipv4)\n");
    dprintf(fd, "              [-p <port>] -- The Server Listening Port\n");
    dprintf(fd, "              [-b <backlog>] -- Backlog\n");
}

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

int main(int argc, char* argv[])
{
    struct sigaction act;
    memset(&act, 0, sizeof(act));
    act.sa_handler = sig_handle;

    if (sigaction(SIGINT, &act, NULL) == -1) {
        perror("sigaction<SIGINT>");
        exit(EXIT_FAILURE);
    }
    if (sigaction(SIGQUIT, &act, NULL) == -1) {
        perror("sigaction<SIGQUIT>");
        exit(EXIT_FAILURE);
    }

    int ret = 0;

    const char* ip_s = NULL;
    int port = 0;
    int backlog = 10;

    int opt;
    while ((opt = getopt(argc, argv, ":b:i:p:")) != -1) {
        switch (opt) {
            case 'b': {
                if (get_int(optarg, &backlog) != 0 || backlog <= 0) {
                    dprintf(STDERR_FILENO, "[%s] isn't a valid backlog\n", optarg);
                    exit(EXIT_FAILURE);
                }
                break;
            }

            case 'i': ip_s = optarg; break;
            
            case 'p': {
                if (get_int(optarg, &port) != 0 || port < 0) {
                    dprintf(STDERR_FILENO, "[%s] isn't a valid port\n", optarg);
                    exit(EXIT_FAILURE);
                }
                break;
            }
            
            case '?': {
                dprintf(STDERR_FILENO, "Unknown option [%c]\n", optopt);
                cmd_help(STDERR_FILENO);
                exit(EXIT_FAILURE);
            }

            case ':': {
                dprintf(STDERR_FILENO, "[-%c] missing argument\n", optopt);
                cmd_help(STDERR_FILENO);
                exit(EXIT_FAILURE);
            }
        }
    }

    if (optind < argc) {
        dprintf(STDERR_FILENO, "Unknown argument [%s]\n", argv[optind]);
        cmd_help(STDERR_FILENO);
        exit(EXIT_FAILURE);
    }

    if (ip_s == NULL) {
        dprintf(STDERR_FILENO, "Miss option [-i <ip>]\n");
        cmd_help(STDERR_FILENO);
        exit(EXIT_FAILURE);
    }

    struct sockaddr_in listen_addr;
    memset(&listen_addr, 0, sizeof(listen_addr));

    listen_addr.sin_family = AF_INET;
    listen_addr.sin_port = htons(port);
    if ((ret = inet_pton(AF_INET, ip_s, &listen_addr.sin_addr)) != 1) {
        if (ret == 0) {
            dprintf(STDERR_FILENO, "[%s] isn't a valid ip\n", ip_s);
        }
        perror("inet_pton");
        exit(EXIT_FAILURE);
    }

    int listen_sock = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_sock == -1) {
        perror("socket");
        exit(EXIT_FAILURE);
    }
    
    if (bind(listen_sock, (struct sockaddr*)&listen_addr, sizeof(listen_addr)) != 0) {
        perror("bind");
        CLOSE(listen_sock, "close<listen sock>");
        exit(EXIT_FAILURE);
    }
    
    if (listen(listen_sock, backlog) != 0) {
        perror("bind");
        CLOSE(listen_sock, "close<listen sock>");
        exit(EXIT_FAILURE);
    }
    
    print_sock_name(listen_sock, "LISTEN");
    
    struct sockaddr_in client_addr;
    socklen_t client_addr_len = sizeof(client_addr);
    
    while (running) {
        int client_sock = accept(listen_sock, (struct sockaddr*)&client_addr, &client_addr_len);
        if (client_sock == -1) {
            if (errno == EINTR) {
                continue;
            }

            perror("accept");
            CLOSE(listen_sock, "close<listen sock>");
            exit(EXIT_FAILURE);
        }

        print_peer_name(client_sock, "CLIENT");
        
        const char* msg = "Hi! I'm Flmpx";

        int write_l = write(client_sock, msg, strlen(msg));
        if (write_l == -1) {
            perror("write");
            CLOSE(listen_sock, "close<listen sock>");
            CLOSE(client_sock, "close<client sock>");
            exit(EXIT_FAILURE);
        }

        CLOSE(client_sock, "close<client sock>");
    }

    CLOSE(listen_sock, "close<listen sock>");

    return 0;
}