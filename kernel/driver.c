#include "driver.h"
#include "ata.h"
#include "keyboard.h"
#ifndef MINIMAL
#include "ahci.h"
#include "mouse.h"
#include "usb.h"
#include "nvme.h"
#include "nic.h"
#include "hda.h"
#endif

static driver_t *g_drivers[DRIVER_MAX];
static int g_driver_count;

static driver_t g_ata_driver = {
    "ata", "ATA PIO disk driver", ata_init, 0, 0
};
#ifndef MINIMAL
static driver_t g_ahci_driver = {
    "ahci", "AHCI SATA driver", ahci_init, 0, 0
};
#endif
static driver_t g_kbd_driver = {
    "keyboard", "PS/2 keyboard driver", keyboard_init, 0, 0
};
#ifndef MINIMAL
static driver_t g_mouse_driver = {
    "mouse", "PS/2 mouse driver", mouse_init, 0, 0
};
static driver_t g_usb_driver = {
    "usb", "USB UHCI controller driver", usb_init, 0, 0
};
static driver_t g_nvme_driver = {
    "nvme", "NVMe SSD driver", nvme_init, 0, 0
};
static driver_t g_nic_driver = {
    "nic", "E1000 network driver", nic_init, 0, 0
};
static driver_t g_hda_driver = {
    "hda", "Intel HD Audio driver", hda_init, 0, 0
};
#endif

static int s_strcmp(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

void drivers_init(void) {
    g_driver_count = 0;
    driver_register(&g_ata_driver);
    driver_register(&g_kbd_driver);
#ifndef MINIMAL
    driver_register(&g_ahci_driver);
    driver_register(&g_mouse_driver);
    driver_register(&g_usb_driver);
    driver_register(&g_nvme_driver);
    driver_register(&g_nic_driver);
    driver_register(&g_hda_driver);
#endif
    for (int i = 0; i < g_driver_count; i++) {
        extern void ser_puts(const char *);
        ser_puts("[drv] ");
        ser_puts(g_drivers[i]->name);
        ser_puts("\n");
        if (g_drivers[i]->init && g_drivers[i]->init() == 0)
            g_drivers[i]->loaded = 1;
    }
}

int driver_register(driver_t *d) {
    if (g_driver_count >= DRIVER_MAX) return -1;
    g_drivers[g_driver_count++] = d;
    return 0;
}

int driver_unregister(const char *name) {
    for (int i = 0; i < g_driver_count; i++) {
        if (g_drivers[i]->loaded) return -1;
        if (s_strcmp(name, g_drivers[i]->name) == 0) {
            g_drivers[i] = g_drivers[--g_driver_count];
            return 0;
        }
    }
    return -1;
}

int driver_load(const char *name) {
    for (int i = 0; i < g_driver_count; i++) {
        if (s_strcmp(name, g_drivers[i]->name) == 0 && !g_drivers[i]->loaded) {
            if (g_drivers[i]->init && g_drivers[i]->init() == 0) {
                g_drivers[i]->loaded = 1;
                return 0;
            }
            return -1;
        }
    }
    return -1;
}

int driver_unload(const char *name) {
    for (int i = 0; i < g_driver_count; i++) {
        if (s_strcmp(name, g_drivers[i]->name) == 0 && g_drivers[i]->loaded) {
            if (g_drivers[i]->deinit) g_drivers[i]->deinit();
            g_drivers[i]->loaded = 0;
            return 0;
        }
    }
    return -1;
}

driver_t *driver_find(const char *name) {
    for (int i = 0; i < g_driver_count; i++) {
        if (s_strcmp(name, g_drivers[i]->name) == 0)
            return g_drivers[i];
    }
    return 0;
}

int driver_list(driver_t **buf, int max) {
    int n = g_driver_count;
    if (n > max) n = max;
    for (int i = 0; i < n; i++) buf[i] = g_drivers[i];
    return g_driver_count;
}
