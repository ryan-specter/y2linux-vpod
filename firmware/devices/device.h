/*
 * firmware/devices/device.h — Target device hardware profile selector.
 *
 * Defaults to Innioasis Y2 (Y2Linux / Iridium).
 * Pass -DIR_DEVICE_Y1_NUGGET=1 to build for Innioasis Y1 running
 * Nugget OS (Linux 6.18.56 + InniLib 2.0).
 */
#ifndef IRIDIUM_DEVICES_DEVICE_H
#define IRIDIUM_DEVICES_DEVICE_H

#if defined(IR_DEVICE_Y1_NUGGET) && IR_DEVICE_Y1_NUGGET
#include "y1_nugget/device.h"
#else
#include "y2/device.h"
#endif

#endif /* IRIDIUM_DEVICES_DEVICE_H */
