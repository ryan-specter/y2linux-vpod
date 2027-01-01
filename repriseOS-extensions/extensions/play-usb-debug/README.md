# Play USB Debug

Keeps RepriseOS's USB Debug switch on for vPod Play. A Play build boots the
guest silently and drives it from the host, so the switch has to be on without
anyone opening Settings > USB Debug.

The USB Debug extension stores its switches in its own data folder; at boot
this module reads `Debugging` (`/Reprise/Data/Extensions/usb-debug/.settings/0003`)
and writes it on when it is missing or off, and writes `Disk Mode` (`0002`) off
when it is missing so the guest keeps answering the host. The host seeds the
same records before the first boot.

The last line written to this extension's data folder (`status`) is `on` when
the switch was already on, `set` when this module wrote it and `failed` when
the card refused the write.

| | |
|---|---|
| Default | on (the module only exists in a build that stages it) |
| Settings | none |
| Memory | image only |
