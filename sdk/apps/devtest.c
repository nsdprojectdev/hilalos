#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

static int fail;

static void check(const char *name, int ok) {
    printf("[%s] %s\n", ok ? "OK" : "FAIL", name);
    if (!ok) fail++;
}

int main(void) {
    unsigned char buf[32];
    int fd;

    fd = open("/dev/zero", O_RDONLY);
    check("open /dev/zero", fd >= 0);
    if (fd >= 0) {
        memset(buf, 0xAA, sizeof(buf));
        int n = (int)read(fd, buf, sizeof(buf));
        int all0 = (n == (int)sizeof(buf));
        for (unsigned i = 0; i < sizeof(buf); i++) if (buf[i]) all0 = 0;
        check("read zeros", all0);
        close(fd);
    }

    fd = open("/dev/null", O_RDWR);
    check("open /dev/null", fd >= 0);
    if (fd >= 0) {
        check("write null", write(fd, "junk", 4) == 4);
        check("read null", read(fd, buf, sizeof(buf)) == 0);
        close(fd);
    }

    fd = open("/dev/random", O_RDONLY);
    check("open /dev/random", fd >= 0);
    if (fd >= 0) {
        memset(buf, 0, sizeof(buf));
        int n = (int)read(fd, buf, 16);
        int nonzero = 0;
        for (int i = 0; i < n; i++) if (buf[i]) nonzero = 1;
        check("random bytes", n == 16 && nonzero);
        close(fd);
    }

    fd = open("/dev/console", O_WRONLY);
    check("open /dev/console", fd >= 0);
    if (fd >= 0) {
        const char *msg = "console: hello via /dev\n";
        check("write console", write(fd, msg, strlen(msg)) == (int)strlen(msg));
        close(fd);
    }

    fd = open("/dev/kbd", O_RDONLY);
    check("open /dev/kbd", fd >= 0);
    if (fd >= 0) {
        int n = (int)read(fd, buf, sizeof(buf));
        check("kbd nonblocking", n >= 0);
        close(fd);
    }

    check("dev dir is directory", open("/dev", O_RDONLY) < 0);

    printf("devtest: %d failure(s)\n", fail);
    return fail ? 1 : 0;
}
