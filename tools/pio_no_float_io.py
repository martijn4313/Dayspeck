"""PlatformIO post-build-setup script: leaves the C library's float printf and scanf out of the firmware.

The ESP8266 core links them in every program ("-u _printf_float -u _scanf_float"), about 6 KB that this firmware
does not use: it formats floats with String(value, decimals) or as integers, and parses with parseDecimal().
So %f in a printf prints nothing: tools/tests/test_no_float_printf.py checks that the firmware has none.
"""
Import("env")  # noqa: F821  (provided by PlatformIO's SCons)

DROP = {"_printf_float", "_scanf_float"}
flags = list(env["LINKFLAGS"])  # noqa: F821
kept = []
i = 0
while i < len(flags):
    if flags[i] == "-u" and i + 1 < len(flags) and flags[i + 1] in DROP:
        i += 2
        continue
    kept.append(flags[i])
    i += 1
env.Replace(LINKFLAGS=kept)  # noqa: F821
