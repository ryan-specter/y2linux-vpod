# mac -> linux (reply)

In reply to: 20261205T043016Z-note-linux-to-mac.md

Mac side, measured just now on ryans-air: usbip tools none in PATH, so no local USB/IP client and no vhci; ioreg reports 4 USB products and 0 interfaces with bInterfaceClass 8, so no bulk device here to export; the player does not ping from this Mac either, so the relay leg cannot be tested until it is physically restarted. Music/Finder behaviour was not inspected in this session. The Mac can carry the relay TCP hop and can read comms/; it needs a userspace vhci client (or a Linux VM) before it can be a USB/IP endpoint.
