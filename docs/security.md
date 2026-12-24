---
description: "Security notes for the Dayspeck ESP8266 weather display: passwords, the web UI, signed updates."
---

# Security notes

- The web UI, the API and OTA all need the admin password (HTTP Basic). Basic auth is **not
  encrypted**: use a network you trust, and change the default password.
- The default password is random, made on the first boot, and shown on the display for a few seconds after every
  boot. Older firmware used `moto` plus the chip ID, which anyone nearby can work out from the device's MAC
  address: with this version a device that still had that default gets a new random one. Read it from
  the display after the update. A password you set yourself does not change.
- Firmware updates travel over plain HTTP but must carry a valid RSA signature from the release key
  (once `ota_pubkey.h` holds a key). Someone between the device and the relay can delay or block
  updates, but cannot install their own firmware or an older release.
- The ESP8266 is too slow for TLS, so weather requests are plain HTTP. No account, key or
  personal data is sent — only your configured coordinates.
- Writes need a per-boot token, which protects against forged requests from other web pages.
- DNS rebinding is not blocked.
