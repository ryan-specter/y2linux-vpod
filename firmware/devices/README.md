# Device Profiles

Each target device lives in its own subdirectory under `firmware/devices/<id>/`
with two files:

- `device.h` — hardware paths, panel/backlight limits, key mappings, and
  capability flags (`IR_DEV_*`).
- `build.env` — compiler architecture flags (`DEV_ARCH_CFLAGS`), runner binary
  name (`DEV_RUNNER_BIN`), and feature toggles (`DEV_HAS_GPU_DRM`,
  `DEV_BUILD_Y2_EXTRAS`).

## Built-in Devices

| ID | Device | Status |
|---|---|---|
| `y2` | Innioasis Y2 (MT6582 / Y2Linux 6.18) | Default |
| `nugget_y1` | Innioasis Y1 (MT6572 / Nugget OS) | In progress |

## Building for a Device

```sh
# List available device profiles
tools/build-poc.sh --list-devices

# Build for Innioasis Y2 (default)
tools/build-poc.sh
tools/build-poc.sh --device y2

# Build for Innioasis Y1 (Nugget)
tools/build-poc.sh --device nugget_y1
```

## Adding a New Device

1. Copy `firmware/devices/nugget_y1/` (or `y2/`) to `firmware/devices/<new_id>/`.
2. Update `device.h` with the new device's sysfs paths, backlight range,
   storage paths, button mappings, and capability flags.
3. Update `build.env` with the CPU/ABI flags and whether DRM/GPU libs are
   available.
4. Run `tools/build-poc.sh --device <new_id>`. No changes to `build-poc.sh` or
   `firmware/devices/device.h` are required.
