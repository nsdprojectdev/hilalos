#include "net.h"
#include "string.h"

int eth_build_frame(u8 *dst_mac, u16 ethertype, u8 *payload, u32 payload_len, u8 *frame_out) {
    eth_hdr_t *hdr = (eth_hdr_t*)frame_out;
    u8 src_mac[ETH_ALEN];
    
    nic_get_mac(src_mac);
    
    memcpy(hdr->dst, dst_mac, ETH_ALEN);
    memcpy(hdr->src, src_mac, ETH_ALEN);
    hdr->type = htons(ethertype);
    
    memcpy(frame_out + ETH_HLEN, payload, payload_len);
    return ETH_HLEN + payload_len;
}

int eth_parse_frame(u8 *frame, u32 len, u8 **payload_out, u32 *payload_len, u16 *ethertype) {
    if (len < ETH_HLEN) return -1;
    
    eth_hdr_t *hdr = (eth_hdr_t*)frame;
    *ethertype = ntohs(hdr->type);
    *payload_out = frame + ETH_HLEN;
    *payload_len = len - ETH_HLEN;
    return 0;
}