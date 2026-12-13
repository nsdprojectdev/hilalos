#ifndef HDA_H
#define HDA_H

#include "hilalos.h"

int hda_init(void);
int hda_num(void);
void hda_diag(void);
u32 hda_cmd(u32 nid, u32 verb, u32 param);
void hda_conns(u32 nid);
void hda_setup(void);
void hda_play(void);

#endif
