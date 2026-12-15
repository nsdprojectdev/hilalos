/* keylog: print every SYS_GETKEY code (decimal) to stdout.
 * Exits after printing a line containing "END" typed as E N D
 * (shift needed for uppercase; sendkey shift-e etc.) or after
 * 200 keys.  Used to probe the guest keyboard path from QEMU. */
#include <unistd.h>
#include <stdio.h>

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    printf("KEYLOG READY\n");
    int n = 0;
    int e = 0, d = 0;
    while (n < 200) {
        int k = getkey();
        if (k < 0) { usleep(2000); continue; }
        printf("K %d\n", k);
        n++;
        if (k == 'E') e = 1;
        else if (k == 'N' && e) d = 1;
        else if (k == 'D' && d) break;
        else { e = 0; d = 0; }
    }
    printf("KEYLOG DONE\n");
    return 0;
}
