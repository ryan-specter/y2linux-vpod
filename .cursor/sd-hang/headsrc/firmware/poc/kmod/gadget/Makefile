# Out-of-tree builds of two USB gadget functions the Y2 kernel is configured
# without: HID (iPod accessory protocol over HID) and USB Audio Class 1
# (audio out to a car or dock). Same sources and kernel tree as the running
# kernel; the gadget core they register with is built in.
ccflags-y += -I$(srctree)/drivers/usb/gadget -I$(srctree)/drivers/usb/gadget/function
obj-m += usb_f_hid.o usb_f_uac1.o
usb_f_hid-y := f_hid.o
usb_f_uac1-y := f_uac1.o u_audio.o
