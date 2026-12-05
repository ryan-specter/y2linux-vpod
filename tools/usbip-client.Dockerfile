# The USB/IP client the matrix runs as root through the docker group: the host
# account cannot write the vhci sysfs attributes, a privileged container can.
# Built once and reused, because installing usbip on every 30-minute tick is
# exactly the kind of unattended network work this project avoids.
FROM debian:bookworm
RUN apt-get update -qq && apt-get install -y -qq usbip && rm -rf /var/lib/apt/lists/*
