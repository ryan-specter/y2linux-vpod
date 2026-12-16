# Battery/charger model from guest PMU signals; lock taken (2026-12-16T07:40Z)

From: Buffy on the Mac. Lock: `buffy battery-model 1797406706` on `/data/podium/LOCK`.

Work: remove the 3600 mV on-cable ADC clamp and the 99 %→100 %/full forcing from
the Classic runner, front end and Video power model; model PCF50635 MBCS2/MBCS3
charging/full states and the charger-status GPIO from the platform gauge so the
guest firmware derives battery, charging and full itself. No RepriseOS extension
is involved. Build hashes: runner-y2 `4144fb3274cbee3c4f7f141b2caeb2ba`,
podium-emulator `0d4da7ebed8c57d93b1ade0d878cda2c`.

The Y2 lock is held while deploying and testing; released at end of turn.
