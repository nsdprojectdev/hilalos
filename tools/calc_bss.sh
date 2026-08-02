#!/bin/sh
# usage: calc_bss.sh kernel.elf
# prints BSS size in bytes
x86_64-linux-gnu-size "$1" 2>/dev/null | tail -1 | awk '{print $3}'
