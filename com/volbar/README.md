# Volume bar (test version)

Shows the volume on the CIC HIGH's screen for 3 seconds after it changes: over the iDrive menus and over CarPlay. **Not run on
a CIC yet.** Made for 2026.12.16; CarPlay's files are not changed.

| Part | Where it runs | What it does |
| --- | --- | --- |
| `src/shim.c` → `VolBar.so` | HmiMain, from the flash | starts `start.sh`, loads the hook once that allows it |
| `src/volhook.c` → `libvolhook.so` | HmiMain, from the hard disk | gets each message for HmiMain's audio master and wakes the bar |
| `src/volbar.c` → `volbar` | its own process | draws on a free hardware layer, keeps the log |
| `installer/start.sh` | | crash guard: a new crash dump or two unfinished starts hold everything off |

There is no polling: the bar sleeps until a message comes. While it is visible it checks its layer every 50 ms.

The hook replaces entry 8 (incoming message) in the vtables of the `CPxyAudioMaster` classes. It finds them by name, and only
takes those with the same base as `CPxyVehicle::CDippedBeam`. CarPlay does not hook these. HmiMain's own function always runs
first.

Not known until a car has shown it: whether `CVolumeActual` gets messages without being asked, how they look, and what mute
looks like. So the log keeps every message, and the byte that holds the volume is learned from the knob (`src/learn.h`).

## Build and test

Debian / Ubuntu: `gcc-sh4-linux-gnu g++-sh4-linux-gnu libc6-dev-sh4-cross qemu-user mksh`. No QNX SDK.

    python3 tools/build.py VERSION     # out/usb/ and out/volbar-VERSION.zip
    tests/run.sh NEW_FOLDER            # about 40 s

The tests run the SH4 code under qemu against stand-ins for HmiMain and libgf, and the scripts under mksh.
Stick, switches and logs: [installer/README.txt](installer/README.txt).
