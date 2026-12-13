#!/bin/bash
set -u
IMG=/tmp/diag_autogui.img
KSZ=$(stat -c%s /home/nsd/hilal_os/build/autogui_kernel.hbo)
echo "KSZ=$KSZ"
echo "=== identity checks (informational) ==="
md5sum /home/nsd/hilal_os/build/autogui_kernel.hbo
dd if=$IMG bs=1 skip=32768 count=$KSZ status=none | md5sum
dd if=$IMG bs=1 skip=327680 count=$KSZ status=none | md5sum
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
if [ -z "$D" ]; then echo NO_STICK_FOUND; lsblk -o NAME,SIZE,RM,TRAN,MOUNTPOINT 2>/dev/null; echo DONE5; exit 1; fi
lsblk -o NAME,SIZE,RM,TRAN,MOUNTPOINT $D 2>/dev/null | head -5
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
echo DONE5
