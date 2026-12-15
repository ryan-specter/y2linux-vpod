#!/bin/sh
# Reproduce the Cover Flow measurement on the player. Run on the host; needs
# the y2 SSH key and the player at 192.168.1.248.
#
# Preconditions: the guest is on Music > Cover Flow and its Backlight is long
# enough that the panel stays lit (the acceptance capture used Always On).
# The key cadence is 0.33 s: the wheel keeps the carousel animating and the
# guest awake between the status pairs. The runner prints a `st ... gt=...`
# line and a `time: ... presents N` line every ~2 s; both are read from
# /data/podium/run/runner.log.
#
# fps = (presents2 - presents1) / ((gt2 - gt1) / 1000)

PLAYER="${PLAYER:-root@192.168.1.248}"
KEY="${KEY:-$HOME/.ssh/y2_ed25519}"

ssh -i "$KEY" "$PLAYER" 'cat > /tmp/cfmeasure.sh' <<'REMOTE'
#!/bin/sh
K=/data/podium/run/keys.fifo
pair() { grep -a "st pc=\|time: handlers" /data/podium/run/runner.log | tail -n 2; }
six() { i=0; while [ "$i" -lt 6 ]; do printf "e" > "$K"; sleep 0.33; i=$((i+1)); done; }
echo "--- t0"; pair
six; echo "--- t2"; pair
six; echo "--- t4"; pair
six; echo "--- t6"; pair
REMOTE
ssh -i "$KEY" "$PLAYER" 'sh /tmp/cfmeasure.sh'
