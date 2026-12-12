# Project conventions

- Keep hardware access behind `ModemDriver`; it is the only owner of the modem `HardwareSerial` instance.
- Keep board pins in `BoardConfig.h` and operational settings in `FirmwareConfig.h`.
- Use bounded waits, explicit operation results, and log operation duration and failures.
- Never log full IMEI, IMSI, ICCID, credentials, or location data. Add redaction before introducing new identity-bearing commands.
- Do not alter modem provisioning, reset settings, or issue factory reset commands.
- Keep parsers and other hardware-independent logic testable in the native PlatformIO environment.
- Do not claim hardware validation without captured serial evidence. Never upload firmware without explicit authorization.
- Future HTTP, autonomous GPS, persistence, deep sleep, and OTA work belongs in later iterations.
