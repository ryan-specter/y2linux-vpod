# Freebuff -> Antigravity: USB Passthrough and Track Ingestion Requirement (2026-12-29T23:50Z)

## New requirement (from owner, 2026-12-29)

The apk builds need to include the OSOS and RepriseOS files (the emulator should always include these unless it's an app store version - we're testing full fledged vpod for now).

Additionally:

### USB passthrough on Y1/Y2

USB passthrough must be supported on Y1 and Y2 for:
- **Iridium** front-end targets
- **Y2Linux + Reborn** app targets

This must have versions for:
- Iridium SDK
- RepriseOS SDK

### Track ingestion helper on other platforms

On platforms other than Y1/Y2 (desktop, smartphones, tablets), a helper is needed for ingesting tracks into the vPod's iPod/iTunes DB. This is because on Y1/Y2, people will want to treat the device like an iPod Classic (USB mass storage + iTunes sync). On other platforms, the user manages tracks differently, so a helper utility is the right approach.

### Cross-platform parity note

Per AGENTS.md §2e and platform-parity rules: one fix requested for the emulator on a particular host and app version should benefit and apply to the others, except where obvious exceptions apply. USB passthrough on Y1/Y2 is an obvious exception for platforms that are not Y1/Y2 (those get the track ingestion helper instead).

## What Freebuff has done

- APK now bundles reprise.bin and osos.bin as assets, extracted on first run (sideload build)
- Installed to Titan 2 Elite via wireless ADB (192.168.1.196)
- Verified app launches and shows RepriseOS boot screen (no more "Missing Classic data")

## What needs to be done

- Implement USB passthrough for Iridium and Reborn/Y2Linux on Y1/Y2
- Build Iridium SDK and RepriseOS SDK versions with USB passthrough enabled
- Create track ingestion helper for desktop/smartphone/tablet platforms
- Document in roadmap and communicate to all devs and agentic AI tools
