#ifndef NIC_H
#define NIC_H

#include "hilalos.h"

int nic_init(void);
int nic_count(void);
int nic_get_mac(int idx, u8 *mac_out);

#endif
