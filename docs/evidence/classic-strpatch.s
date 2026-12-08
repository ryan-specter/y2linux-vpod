@ A state-free payload for the Classic's bootrom DFU: it needs none of the
@ bootrom's DFU state, so a failure cannot be blamed on g_State or memcpy.
@ It scans IRAM for the UTF-16LE "iPod"/"od" pair of the product string,
@ rewrites "iPod Recovery" to "haxed dfu" plus spaces, and returns to the
@ continuation the shipped payload also uses (0x200048d4).
@
@ Build (toolchain already in firmware/.cache/tools):
@   arm-none-linux-gnueabihf-as -o strpatch.o classic-strpatch.s
@   arm-none-linux-gnueabihf-objcopy -O binary strpatch.o classic-strpatch.bin
@ Run: VPOD_PAYLOAD=docs/evidence/classic-strpatch.bin \
@      firmware/.cache/tools/wInd3x-bin -v haxdfu
@ (the cached wInd3x source has a VPOD_PAYLOAD override in
@ pkg/exploit/haxeddfu.Payload). 148 bytes, fits the 0x178 budget.

	.syntax unified
	.arm
	.text
	.global _start
_start:
	ldr	r0, =0x22000000      @ scan IRAM from the bottom
	ldr	r4, =0x22040000      @ to the top of IRAM1
	ldr	r5, =0x00690050      @ "iP" in UTF-16LE
	ldr	r6, =0x0064006F      @ "od" follows it
loop:
	ldr	r1, [r0]
	cmp	r1, r5
	bne	next
	ldr	r1, [r0, #4]
	cmp	r1, r6
	bne	next
	ldr	r1, =0x00610068      @ "ha"
	str	r1, [r0]
	ldr	r1, =0x00650078      @ "xe"
	str	r1, [r0, #4]
	ldr	r1, =0x00200064      @ "d "
	str	r1, [r0, #8]
	ldr	r1, =0x00750066      @ "fu"
	str	r1, [r0, #12]
	ldr	r1, =0x00200020
	str	r1, [r0, #16]
	str	r1, [r0, #20]
	str	r1, [r0, #24]
	b	done
next:
	add	r0, r0, #2
	cmp	r0, r4
	blo	loop
done:
	ldr	r1, =0x200048d4      @ continue in the USB handler
	bx	r1
