"""Keep legacy C dependencies on GNU17 with the ESP32-S31 toolchain.

The S31 toolchain defaults standalone C translation units to C23.  Several
bundled C libraries intentionally provide their own C17-compatible ``bool``
typedef, so compiling those files as C23 breaks the build before linking.
"""

Import("env")


if env.subst("$PIOENV") == "metalio":
    env.Append(CFLAGS=["-std=gnu17"])
    print("[S31-C] compiling C sources as GNU17")
