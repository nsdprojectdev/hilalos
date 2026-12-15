/* httpsget — minimal TLS 1.2 (RSA/AES128-CBC-SHA256) client.
 * Usage: httpsget <host> <port> [path]
 * Demo trust model: server certificate must self-verify; the
 * CN and SHA-256 fingerprint are printed for inspection. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <tls.h>

struct io {
    int fd;
};

static int io_write(void *c, const uint8_t *buf, size_t len) {
    struct io *io = (struct io *)c;
    size_t off = 0;
    while (off < len) {
        int n = send(io->fd, buf + off, len - off);
        if (n <= 0) return -1;
        off += (size_t)n;
    }
    return 0;
}

static int io_read(void *c, uint8_t *buf, size_t len) {
    struct io *io = (struct io *)c;
    return recv(io->fd, buf, len, 500);
}

static int dev_rng(uint8_t *buf, size_t len) {
    int fd = open("/dev/random", 0);
    size_t off = 0;
    if (fd < 0) return -1;
    while (off < len) {
        int n = read(fd, buf + off, len - off);
        if (n <= 0) {
            close(fd);
            return -1;
        }
        off += (size_t)n;
    }
    close(fd);
    return 0;
}

static void tlog(const char *msg) {
    printf("%s\n", msg);
}

int main(int argc, char **argv) {
    if (argc < 3) {
        printf("usage: httpsget <host> <port> [path]\n");
        return 1;
    }
    const char *host = argv[1];
    int port = atoi(argv[2]);
    const char *path = argc > 3 ? argv[3] : "/";

    int ip = inet_addr(host);
    if (ip == -1) {
        unsigned int resolved = 0;
        if (dns_resolve_host(host, &resolved) != 0) {
            printf("httpsget: cannot resolve %s\n", host);
            return 1;
        }
        ip = (int)resolved;
    }

    int fd = socket();
    if (fd < 0) {
        printf("httpsget: socket failed\n");
        return 1;
    }
    if (connect_ip(fd, (unsigned int)ip, port) != 0) {
        printf("httpsget: connect to %s:%d failed\n", host, port);
        close(fd);
        return 1;
    }
    printf("httpsget: TCP connected to %s:%d\n", host, port);

    static tls_ctx ctx;
    struct io io = { fd };
    tls_init_ctx(&ctx, &io, io_write, io_read, dev_rng);
    ctx.log = tlog;

    if (tls_connect(&ctx, host) != 0) {
        printf("httpsget: TLS handshake FAILED (peer CN=%s)\n", ctx.peer_cn);
        close(fd);
        return 1;
    }
    printf("httpsget: TLS OK, peer CN=%s cert_verified=%d\n",
           ctx.peer_cn, ctx.cert_verified);
    printf("httpsget: cert sha256=");
    for (int i = 0; i < 32; i++) printf("%02x", ctx.peer_cert_sha256[i]);
    printf("\n");

    char req[512];
    int reqlen = sprintf(req, "GET %s HTTP/1.0\r\nHost: %s\r\n\r\n", path, host);
    if (tls_send(&ctx, (const uint8_t *)req, (size_t)reqlen) != 0) {
        printf("httpsget: send failed\n");
        close(fd);
        return 1;
    }

    uint8_t buf[1024];
    int total = 0;
    for (;;) {
        int n = tls_recv(&ctx, buf, sizeof(buf));
        if (n < 0) {
            if (total > 0) break;
            printf("httpsget: recv error\n");
            tls_close(&ctx);
            close(fd);
            return 1;
        }
        if (n == 0) break;
        write(1, buf, (size_t)n);
        total += n;
    }
    tls_close(&ctx);
    close(fd);
    printf("\nhttpsget: %d bytes received\n", total);
    return total > 0 ? 0 : 1;
}
