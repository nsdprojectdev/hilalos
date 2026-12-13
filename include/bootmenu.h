#ifndef BOOTMENU_H
#define BOOTMENU_H

/* HilalOS graphical/text boot menu (boot/rescue mode).
 * Called once at CLI startup. Returns 0 to continue into the shell.
 * Boot actions (local HBO / network HBO) never return.
 * In MINIMAL builds this is a stub that returns 0 immediately. */
int bootmenu_run(void);
int bootmenu_netboot(void);

#endif
