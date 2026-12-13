#ifndef NIC_H
#define NIC_H

#include "hilalos.h"

int nic_init(void);
int nic_count(void);
int nic_get_mac(int idx, u8 *mac_out);
int nic_tx_packet(int idx, const void *data, u32 len);
int nic_rx_packet(int idx, void *out, u32 *olen);
int nic_stats(int idx, u32 *tx, u32 *rx);
int nic_dump(int idx);
int nic_loopback_test(int idx);

#endif
