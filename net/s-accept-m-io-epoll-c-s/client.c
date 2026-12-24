#include <tools.h>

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
#include <signal.h>



/* 是否正在运行 (若终止信号 `SIGINT/SIGQUIT` 来临, 则该值变为 `false` ) */
static volatile sig_atomic_t running = true;

/* 信号处理函数 */
void sig_handle(int sig) {
    running = false;
}

/* 打印帮助信息 */
void cmd_help(int fd) {
    dprintf(fd, "Usage: client [-i <ip>]\n");
    dprintf(fd, "              [-i <ip>] -- The Server IP(only ipv4)\n");
    dprintf(fd, "              [-p <port>] -- The Server Port\n");
}


int parse_cmd_to_addr(int argc, char* argv[], struct sockaddr_in* addr) {
    const char* ip_s = NULL;
    int port = -1;
    
    int opt;
    while ((opt = getopt(argc, argv, ":i:p:")) != -1) {
        switch (opt) {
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
    
    if (ip_s == NULL || port == -1) {
        if (ip_s == NULL) {
            dprintf(STDERR_FILENO, "Miss option [-i <ip>]\n");
        }
        if (port == -1) {
            dprintf(STDERR_FILENO, "Miss option [-p <port>]\n");
        }
    
        cmd_help(STDERR_FILENO);
        return -1;
    }

    memset(addr, 0, sizeof(*addr));
    
    addr->sin_family = AF_INET;
    addr->sin_port = htons(port);
    int ret = ret = inet_pton(AF_INET, ip_s, &(addr->sin_addr));
    if (ret != 1) {
        if (ret == 0) {
            dprintf(STDERR_FILENO, "[%s] isn't a valid ip\n", ip_s);
        }
        perror("inet_pton");
        return -1;
    }

    return 0;
}

/* 交互 */
int chat(int server_sock, struct sockaddr_in* server_addr) {
    if (connect(server_sock, (struct sockaddr*)server_addr, sizeof(*server_addr)) != 0) {
        perror("connet");
        return -1;
    }

    print_sock_name(server_sock, "LOCAL");
    print_peer_name(server_sock, "SERVER");

    char buf[BUF_SIZE];
    int size = 0;

    while (running) {
        size = 0;

        dprintf(STDOUT_FILENO, "Enter msg: ");
        char ch;
        while ((ch = getchar()) != '\n') {

            if (ch == EOF) {
                running = false;
                break;
            }

            buf[size++] = ch;

            if (size >= BUF_SIZE) {
                int l = write_ignore_sig(server_sock, buf, BUF_SIZE);
                
                if (l == -1) {
                    perror("write");
                    return -1;
                }
                size = 0;
            }
        }

        buf[size] = '\0';
        int l = write_ignore_sig(server_sock, buf, size + 1); // 多发送一个 `\0` 作为结尾
        
        if (l == -1) {
            perror("write");
            return -1;
        }
    }

    return 0;
}

int main(int argc, char* argv[]) 
{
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
    
    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    
    if (parse_cmd_to_addr(argc, argv, &server_addr) == -1) {
        exit(1);
    }
    
    
    int server_sock = socket(AF_INET, SOCK_STREAM, 0);
    if (server_sock == -1) {
        perror("socket");
        exit(1);
    }
    
    if (chat(server_sock, &server_addr) == -1) {
        CLOSE(server_sock, "close<server sock>");
        exit(1);
    }

    CLOSE(server_sock, "close<server sock>");

    return 0;
}