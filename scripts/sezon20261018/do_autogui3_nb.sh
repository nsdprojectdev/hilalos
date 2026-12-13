#!/bin/bash
set -u
IMG=/tmp/diag_autogui.img
ORIG=/home/nsd/hilal_os/boot/autogui.img
KSZ=$(stat -c%s /home/nsd/hilal_os/build/autogui_kernel.hbo)
echo "KSZ=$KSZ"
ls -la /home/nsd/hilal_os/build/hilalos.sys $ORIG $IMG 2>&1
md5sum /home/nsd/hilal_os/build/hilalos.sys 2>/dev/null
OFF=$((640*512))
SZ=$(stat -c%s $IMG)
OSZ=$(stat -c%s $ORIG)
echo "SZ=$SZ OSZ=$OSZ OFF=$OFF"
LIM=$((SZ-OFF)); [ $((OSZ-OFF)) -lt $LIM ] && LIM=$((OSZ-OFF))
echo "=== FAT region cmp (fresh vs original) ==="
if cmp -n $LIM -i $OFF:$OFF $IMG $ORIG; then echo FAT_REGION_IDENTICAL; else echo FAT_REGION_DIFFERS; fi
echo "=== stage1+stage2 cmp ==="
cmp -n 1024 $IMG $ORIG && echo STAGE_IDENTICAL || echo STAGE_DIFFERS
echo "=== kernel region cmp ==="
cksz=$(dd if=$IMG bs=512 skip=64 count=287 status=none | md5sum | cut -d' ' -f1)
oksz=$(dd if=$ORIG bs=512 skip=64 count=287 status=none | md5sum | cut -d' ' -f1)
echo "FRESH_K=$cksz ORIG_K=$oksz"
[ "$cksz" = "$oksz" ] && echo K_REGION_SAME || echo K_REGION_DIFF

if cmp -n $LIM -i $OFF:$OFF $IMG $ORIG >/dev/null 2>&1; then
  echo "=== WRITE PHASE ==="
  D=""
  for b in /sys/block/sd*; do
    N=${b##*/}
    [ -r $b/size ] || continue
    SZb=$(( 512 * $(cat $b/size) ))
    RM=$(cat $b/removable 2>/dev/null || echo 0)
    [ "$RM" = "1" ] || continue
    [ $SZb -gt 1000000000 ] || continue
    D=/dev/$N; break
  done
  echo "TARGET=$D"
  [ -n "$D" ] || { echo NO_STICK_FOUND; echo DONE3; exit 1; }
  sudo -n umount ${D}* 2>/dev/null; sleep 1
  sudo -n dd if=$IMG of=$D bs=4M conv=fsync 2>&1 | tail -2
  sync; sleep 2
  A=$(sudo -n dd if=$D bs=4M count=16 status=none | md5sum | cut -d' ' -f1)
  B=$(md5sum $IMG | cut -d' ' -f1)
  echo "READBACK=$A"
  echo "IMGFILE=$B"
  [ "$A" = "$B" ] && echo IMG_MATCH || echo IMG_MISMATCH
  sudo -n dd if=$D bs=512 skip=64 count=287 status=none | cmp -n $KSZ - /home/nsd/hilal_os/build/autogui_kernel.hbo && echo KERNEL_MATCH || echo KERNEL_MISMATCH
  MBR=$(sudo -n dd if=$D bs=512 count=1 status=none | od -An -tx1 -j510 -N2 | tr -d ' \n')
  echo "MBR=$MBR"
  [ "$MBR" = "55aa" ] && echo MBR_OK || echo MBR_BAD
  echo WRITE_DONE
else
  echo FAT_DIFF_STOP_WRITE
fi
echo DONE3
