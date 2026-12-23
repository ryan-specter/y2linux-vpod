#!/bin/bash
# One USB-rig case inside a privileged container on the Colima VM.
# Env: BODY DISK RUNNER CASE OUT SECS MODE(=reprise|rockbox) [RUNNER_ENV...]
set -u
mkdir -p /run/podium /tmp/rtmp
echo 0 > /run/podium/usb-cable-sim
: > "$OUT"
log() { echo "$(date -u +%H:%M:%SZ) $*" | tee -a "$OUT"; }
run_runner() {
  env RUNNER_TMP=/tmp/rtmp/ VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=96 \
      PODIUM_USB_CABLE=sim PODIUM_USB_HOST=1 \
      PODIUM_UDC_DRIVER=dummy_udc PODIUM_UDC_DEVICE=dummy_udc.0 \
      PODIUM_GUID=000A2700137F2820 \
      "$@" \
      timeout ${SECS:-180} "$RUNNER" "$BODY" "$DISK" >> "$OUT" 2>&1
}
start_runner() {
  ( end=$(( $(date +%s) + ${SECS:-180} ));
    while [ "$(date +%s)" -lt "$end" ]; do
      left=$(( end - $(date +%s) )); [ "$left" -gt 0 ] || break
      run_runner "$@"
      rc=$?
      echo "runner exit $rc at $(date -u +%H:%M:%SZ)" >> "$OUT"
      [ "$rc" = 75 ] || break
    done ) &
  RPID=$!
}
dev_name() { lsblk -dn -o NAME,TRAN 2>/dev/null | awk '$2=="usb"{print $1; exit}'; }
wait_dev() {
  dev=""
  for i in $(seq 1 ${1:-120}); do
    dev=$(dev_name)
    [ -n "$dev" ] && [ -b "/dev/$dev" ] && [ "$(cat /sys/block/$dev/size 2>/dev/null)" != 0 ] && break
    dev=""; sleep 1
  done
  if [ -n "$dev" ]; then log "attach $2: $dev after ${i}s"; else log "attach $2: NONE"; return 1; fi
  sleep 2
}
part_of() {
  p=$(lsblk -nr -o NAME,FSTYPE "/dev/$dev" 2>/dev/null | awk '$2=="vfat"{print $1; exit}')
  [ -n "$p" ] && { echo "/dev/$p"; return; }
  p=$(lsblk -nr -o NAME,TYPE "/dev/$dev" 2>/dev/null | awk '$2=="part"{print $1; exit}')
  [ -n "$p" ] && { echo "/dev/$p"; return; }
  echo "/dev/$dev"
}
do_mount() {
  log "lsblk: $(lsblk -o NAME,SIZE,FSTYPE,LABEL "/dev/$dev" 2>&1 | tr '\n' '|')"
  log "devnodes: $(ls /dev/${dev}* 2>&1 | tr '\n' ' ')"
  partx -u "/dev/$dev" >/dev/null 2>&1 || true
  part=$(part_of); mkdir -p /mnt/vpod
  if mount -o rw "$part" /mnt/vpod; then log "mount $1: ok ($part)"; else log "mount $1: FAILED ($part)"; return 1; fi
}
do_umount() { sync; umount /mnt/vpod && log "umount $1: ok" || log "umount $1: FAILED"; }
do_eject() { /usr/bin/eject "/dev/$dev" >/dev/null 2>&1 && log "eject $1: sent" || log "eject $1: FAILED"; sleep 5; }
cable() { echo "$1" > /run/podium/usb-cable-sim; }
fresh() {
  touch /run/podium-usb-bridge
  if [ "$MODE" = rockbox ]; then
    start_runner PODIUM_DISK_VIEW=1 PODIUM_DISK_BYTES=$(cat /rig/rockbox.size) \
      DISK_EXTENTS=/rig/rockbox.extents DISK_WRITE=1 ROCKBOX_ROOT=.rockbox-ipod6g
  else
    start_runner IMAGE_PATCHES=/rig/bodies/patch10.patch
  fi
}
kill_runner() { kill "$RPID" 2>/dev/null; pkill -f "$RUNNER" 2>/dev/null; sleep 1; }

case "$CASE" in
  already)
    n=${N:-1}
    for k in $(seq 1 "$n"); do
      log "== already-connected start $k/$n =="
      cable 1; fresh
      if wait_dev 150 "start$k"; then do_mount "start$k" && { echo "$(date -u +%H:%M:%SZ) start$k" > /mnt/vpod/rig-write-test.txt; do_umount "start$k"; }; fi
      kill_runner
      sleep 2
    done
    ;;
  connect-after)
    log "== connect after start =="
    cable 0; fresh
    sleep ${BOOT_WAIT:-45}
    log "cable in"
    cable 1; touch /run/podium-usb-bridge
    if wait_dev 150 "after"; then do_mount after && { echo "$(date -u +%H:%M:%SZ) after" > /mnt/vpod/rig-write-test.txt; do_umount after; }; fi
    kill_runner
    ;;
  cycle)
    log "== write, eject, replug, read back =="
    cable 1; fresh
    if wait_dev 150 "1"; then
      do_mount 1 && { echo "$(date -u +%H:%M:%SZ) cycle-write" > /mnt/vpod/rig-write-test.txt; do_umount 1; }
      do_eject 1
      log "cable out"; cable 0; sleep 8
      log "cable in"; cable 1; touch /run/podium-usb-bridge
      if wait_dev 150 "2"; then
        do_mount 2 && { log "readback: $(cat /mnt/vpod/rig-write-test.txt 2>&1)"; do_umount 2; }
        do_eject 2
      fi
    fi
    kill_runner
    ;;
  reset-mid-write)
    log "== reset in middle of write =="
    cable 1; fresh
    if wait_dev 150 "1"; then
      if do_mount 1; then
        # 64 MiB write with a reset after 1 second; mount has 250M free.
        ( dd if=/dev/zero of=/mnt/vpod/rig-reset.bin bs=1M count=64 conv=fsync 2>/dev/null; echo $? > /tmp/dd.rc ) &
        DPID=$!
        sleep ${RESET_DELAY:-1}
        log "port reset: $(/rig/usbreset $(dev) 2>&1)"
        wait $DPID; log "dd rc=$(cat /tmp/dd.rc 2>/dev/null)"
        sync
        log "still mounted: $(mountpoint -q /mnt/vpod && echo yes || echo no)"
        do_umount 1
        do_mount 2 && { log "size after: $(stat -c %s /mnt/vpod/rig-reset.bin 2>&1)"; do_umount 2; }
      fi
    fi
    kill_runner
    ;;
esac
log "faults: $(grep -c -E 'FATAL|guest requested reboot|panic' "$OUT")"
log "done"
