/*
 * usb-bulk-client: read a mass-storage LUN over the USB Bulk-Only Transport
 * from userspace, so throughput can be measured on hosts whose usb-storage
 * driver refuses the controller (the vhci_hcd HCD has no DMA and this kernel
 * has HIGHMEM, which usb-storage treats as unsupported).
 *
 * Usage: usb-bulk-client /dev/bus/usb/BBB/DDD [MiB]
 * Prints one line: bytes=<n> seconds=<s> MBps=<n>
 *
 * It performs INQUIRY, READ CAPACITY and then READ(10) of the requested size
 * in 64 KiB chunks through the device's bulk endpoints and times only the data
 * phase. It does not mount anything, writes nothing to the device, and every
 * failure is printed with the stage that failed.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <linux/types.h>

/* usbfs ABI, declared here so the toolchain's headers are not required. */
struct usbdevfs_bulktransfer {
	unsigned int ep;
	unsigned int len;
	unsigned int timeout;
	void *data;
};
#define USBDEVFS_CLAIMINTERFACE _IOR('U', 15, unsigned int)
#define USBDEVFS_RELEASEINTERFACE _IOR('U', 16, unsigned int)
#define USBDEVFS_BULK _IOWR('U', 2, struct usbdevfs_bulktransfer)

#define EP_IN 0x81
#define EP_OUT 0x02
#define CHUNK (64 * 1024)

static int bulk(int fd, unsigned ep, void *data, unsigned len, int timeout_ms)
{
	struct usbdevfs_bulktransfer t = { ep, len, (unsigned)timeout_ms, data };
	int r = ioctl(fd, USBDEVFS_BULK, &t);
	return r < 0 ? -errno : r;
}

/* One Bulk-Only Transport command: CBW out, optional data in, CSW back. */
static int bot(int fd, const uint8_t *cb, int cb_len, void *data, unsigned len,
	       int data_in)
{
	uint8_t cbw[31] = { 'U', 'S', 'B', 'C' };
	static uint32_t tag = 1;
	uint32_t mytag = tag++; /* a new tag per attempt, so a stale CSW cannot match */
	int r;

	memcpy(cbw + 4, &mytag, 4);
	memcpy(cbw + 8, &len, 4);
	cbw[12] = data_in ? 0x80 : 0x00;
	cbw[14] = (uint8_t)cb_len;
	memcpy(cbw + 15, cb, (size_t)cb_len);

	r = bulk(fd, EP_OUT, cbw, sizeof cbw, 5000);
	if (r != (int)sizeof cbw) {
		fprintf(stderr, "CBW failed: %d\n", r);
		return -1;
	}
	if (len && data) {
		r = bulk(fd, data_in ? EP_IN : EP_OUT, data, len, 20000);
		if (r != (int)len) {
			/* A short transfer is not a smaller read: the CSW that follows
			 * would be out of step, so it fails here instead. */
			fprintf(stderr, "data phase short: got %d of %u for opcode 0x%02x\n",
				r, len, cb[0]);
			return -1;
		}
	}
	{
		uint8_t csw[13];
		r = bulk(fd, EP_IN, csw, sizeof csw, 5000);
		if (r != (int)sizeof csw) {
			fprintf(stderr, "CSW failed: %d\n", r);
			return -1;
		}
		if (memcmp(csw, "USBS", 4) != 0 || memcmp(csw + 4, cbw + 4, 4) != 0) {
			fprintf(stderr, "bad CSW signature or tag for opcode 0x%02x\n", cb[0]);
			return -1;
		}
		if (csw[12] != 0) {
			fprintf(stderr, "CSW status %u for opcode 0x%02x\n",
				csw[12], cb[0]);
			return -1;
		}
	}
	return 0;
}

/* The first command after a fresh usbip attach sometimes loses its data phase
 * or comes back short; retry the command a few times before declaring failure,
 * so a transport hiccup does not become a wrong number. */
static int bot_try(int fd, const uint8_t *cb, int cb_len, void *data,
		   unsigned len, int data_in)
{
	int i;
	for (i = 0; i < 5; i++) {
		if (bot(fd, cb, cb_len, data, len, data_in) == 0)
			return 0;
		usleep(200000);
	}
	return -1;
}

static double now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : NULL;
	int mib = argc > 2 ? atoi(argv[2]) : 8;
	uint8_t cdb[16];
	uint8_t buf[64];
	/* The READ(10) data must be consumed, or the next CSW reads the payload. */
	static uint8_t data[CHUNK];
	unsigned iface = 0;
	uint64_t bytes = 0;
	double t0, t1;
	int fd, i;

	if (!path) {
		fprintf(stderr, "usage: %s /dev/bus/usb/BBB/DDD [MiB]\n", argv[0]);
		return 2;
	}
	fd = open(path, O_RDWR);
	if (fd < 0) {
		perror(path);
		return 2;
	}
	if (ioctl(fd, USBDEVFS_CLAIMINTERFACE, &iface) < 0) {
		perror("claim interface 0");
		return 2;
	}

	memset(cdb, 0, sizeof cdb);
	cdb[0] = 0x12; cdb[4] = 36;		/* INQUIRY */
	if (bot_try(fd, cdb, 6, buf, 36, 1) < 0)
		return 3;

	memset(cdb, 0, sizeof cdb);
	cdb[0] = 0x25;				/* READ CAPACITY(10) */
	if (bot_try(fd, cdb, 10, buf, 8, 1) < 0)
		return 3;
	{
		uint32_t last = ((uint32_t)buf[0] << 24) | (buf[1] << 16) |
				(buf[2] << 8) | buf[3];
		uint32_t bs = ((uint32_t)buf[4] << 24) | (buf[5] << 16) |
			      (buf[6] << 8) | buf[7];
		fprintf(stderr, "capacity: %u blocks x %u bytes\n", last + 1, bs);
	}

	t0 = now();
	for (i = 0; i < mib * (1024 * 1024 / CHUNK); i++) {
		uint32_t lba = (uint32_t)i * (CHUNK / 512);
		memset(cdb, 0, sizeof cdb);
		cdb[0] = 0x28;			/* READ(10) */
		cdb[2] = (lba >> 24) & 0xff;
		cdb[3] = (lba >> 16) & 0xff;
		cdb[4] = (lba >> 8) & 0xff;
		cdb[5] = lba & 0xff;
		cdb[7] = (CHUNK / 512) >> 8;
		cdb[8] = (CHUNK / 512) & 0xff;
		if (bot_try(fd, cdb, 10, data, CHUNK, 1) < 0)
			return 4;
		bytes += CHUNK;
	}
	t1 = now();
	printf("bytes=%llu seconds=%.3f MBps=%.2f\n",
	       (unsigned long long)bytes, t1 - t0,
	       (t1 > t0) ? bytes / 1048576.0 / (t1 - t0) : 0.0);

	ioctl(fd, USBDEVFS_RELEASEINTERFACE, &iface);
	close(fd);
	return 0;
}
