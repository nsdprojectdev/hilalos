#ifndef USB_H
#define USB_H

#include "hilalos.h"

int usb_init(void);
int usb_count(void);
int usb_intr_start_first(int addr, int ep_num, int max_pkt);
int usb_intr_poll(u8 *out, int out_len);

int ehci_init(void);
void ehci_report(void);
#endif
void usb_hid_start(void);
