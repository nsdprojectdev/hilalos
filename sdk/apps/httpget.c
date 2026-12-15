/* httpget — minimal HTTP/1.0 GET over the ring3 socket layer.
 * Usage: httpget <host-or-ip> <port> [path]
 * Prints the response body stream to stdout. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc < 3) {
        printf("usage: httpget <host> <port> [path]\n");
        return 1;
    }
    const char *host = argv[1];
    int port = atoi(argv[2]);
    const char *path = argc > 3 ? argv[3] : "/";

    int ip = inet_addr(host);
    if (ip == -1) {   /* NB: valid IPs >= 128.x are negative as int */
        unsigned int resolved = 0;
        if (dns_resolve_host(host, &resolved) != 0) {
            printf("httpget: cannot resolve %s\n", host);
            return 1;
        }
        ip = (int)resolved;
    }

    int fd = socket();
    if (fd < 0) {
        printf("httpget: socket failed\n");
        return 1;
    }
    if (connect_ip(fd, (unsigned int)ip, port) != 0) {
        printf("httpget: connect to %s:%d failed\n", host, port);
        close(fd);
        return 1;
    }

    char req[512];
    int reqlen = sprintf(req, "GET %s HTTP/1.0\r\nHost: %s\r\n\r\n", path, host);
    if (send(fd, req, (size_t)reqlen) < 0) {
        printf("httpget: send failed\n");
        close(fd);
        return 1;
    }

    char buf[512];
    int total = 0;
    for (;;) {
        int n = recv(fd, buf, sizeof(buf), 300);
        if (n < 0) {
            if (total > 0) break;   /* peer closed after data: clean EOF */
            printf("\nhttpget: recv error after %d bytes\n", total);
            close(fd);
            return 1;
        }
        if (n == 0) break;
        write(1, buf, (size_t)n);
        total += n;
    }
    close(fd);
    printf("\nhttpget: %d bytes received\n", total);
    return total > 0 ? 0 : 1;
}
