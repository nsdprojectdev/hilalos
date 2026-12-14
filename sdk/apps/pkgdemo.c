#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    printf("=== pkgdemo: installed from .hlp ===\n");
    char *p = (char *)malloc(64);
    if (!p) {
        printf("malloc failed\n");
        return 1;
    }
    strcpy(p, "hello from package");
    printf("msg: %s (len=%lu)\n", p, (unsigned long)strlen(p));
    free(p);
    printf("pkgdemo done\n");
    return 0;
}
