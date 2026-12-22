#!/bin/sh
# In debian:bookworm (privileged): build OUT with the disk builder, mount its
# data volume and write the three test songs with libgpod.
# usage: sh build-lib-disk.sh OUT.img
set -e
D=firmware/.cache/audio-check; out=$1
apt-get -qq update >/dev/null 2>&1
DEBIAN_FRONTEND=noninteractive apt-get -qq install -y python3 mtools dosfstools gcc pkg-config libgpod-dev >/dev/null 2>&1
gcc -O1 -o /tmp/gpod-add $D/gpod-add.c $(pkg-config --cflags --libs libgpod-1.0)
off=$(CLASSIC_DISK_JSON=1 python3 tools/make-firmware-disk.py $out --minimal-data \
      --rvx firmware/guest/classic-2.0.5/extensions | head -1 | python3 -c 'import json,sys; print(json.load(sys.stdin)["data_offset"])')
echo "data offset $off"
mkdir -p /m; mount -o loop,offset=$off -t vfat $out /m
mkdir -p /m/iPod_Control/Device /m/iPod_Control/iTunes
for i in $(seq 0 19); do mkdir -p /m/iPod_Control/Music/F$(printf %02d $i); done
cp $D/ra-SysInfo /m/iPod_Control/Device/SysInfo; cp $D/ra-SysInfoExtended /m/iPod_Control/Device/SysInfoExtended
T=$D/ra-tracks
/tmp/gpod-add /m $T/POD0002.MP3 "Arpeggio Run" "Podium Test Band" "Rig Tests" 40 \
    $T/POD0003.M4A "Left Right Check" "Podium Test Band" "Rig Tests" 30 \
    $T/POD0001.MP3 "Test Tone Waltz" "Podium Test Band" "Rig Tests" 45 | tail -1
umount /m
dd if=$out of=/tmp/v.img bs=4096 skip=$((off / 4096)) status=none; fsck.fat -n /tmp/v.img | tail -1
