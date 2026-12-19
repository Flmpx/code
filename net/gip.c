/**
 * 一个通过输入 主机名 和 服务名 来获取所有的ip地址的程序 
 */


#include <string.h>
#include <unistd.h>
#include <netdb.h>
#include <sys/socket.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>

void cmd_help(int fd) {
    dprintf(fd, "Usage: gip [-h <hostname>] [-s <servername>]\n");
    dprintf(fd, "            [-h <hostname>] -- The Host Name\n");
    dprintf(fd, "            [-s <servername>] -- The Server Name\n");
}

int main(int argc, char* argv[]) 
{   
    int opt;

    char* hostname = NULL;
    char* servername = NULL;

    while ((opt = getopt(argc, argv, ":h:s:")) != -1) {
        switch (opt) {
            case 'h': hostname = optarg; break;
            case 's': servername = optarg; break;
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

    if (hostname == NULL || servername == NULL) {
        if (hostname == NULL) {
            dprintf(STDERR_FILENO, "Miss option [-h]\n");
        }
        
        if (servername == NULL) {
            dprintf(STDERR_FILENO, "Miss option [-s]\n");
        }

        cmd_help(STDERR_FILENO);
        exit(EXIT_FAILURE);
    }

    struct addrinfo* res = NULL;
    

    int ret = getaddrinfo(hostname, servername, NULL, &res);

    if (ret != 0) {
        dprintf(STDERR_FILENO, "getaddrinfo: %s\n", gai_strerror(ret));
        exit(EXIT_FAILURE);
    }

    for (struct addrinfo* it = res; it != NULL; it = it->ai_next) {
        char ip[INET6_ADDRSTRLEN];
        getnameinfo(it->ai_addr, it->ai_addrlen, ip, sizeof(ip), NULL, 0, NI_NUMERICHOST);
        dprintf(STDOUT_FILENO, "FAM: %s PROTO: %s IP: %s\n", 
                                it->ai_family == AF_INET6 ? "ipv6" : "ipv4", 
                                it->ai_socktype == SOCK_STREAM ? "tcp": "udp",
                                ip);
    }

    freeaddrinfo(res);

    return 0;
}