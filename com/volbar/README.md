# Volume bar (test version)

Shows the volume on the CIC HIGH's screen for 3 seconds after it changes: over the iDrive menus, films and CarPlay,
but not over a camera or PDC. Made for
2026.12.16; CarPlay's files are not changed.

**State:** the first version (vb1) showed the bar over the iDrive menus on one CIC HIGH. Over CarPlay, mute and the changes
since then are only tested here.

| Part | Where it runs | What it does |
| --- | --- | --- |
| `src/shim.c` → `VolBar.so` | HmiMain, from the flash | starts `start.sh`, loads the hook once that allows it |
| `src/volhook.c` → `libvolhook.so` | HmiMain, from the hard disk | is told of the volume and of mute, and wakes the bar |
| `src/volbar.c` → `volbar` | its own process | draws on a free hardware layer, keeps the log |
| `installer/start.sh` | | crash guard: a new crash dump of HmiMain or two unfinished starts hold everything off |

There is no polling: the bar sleeps until a message comes. While it is visible it checks its layer and the application in
front every 50 ms.

Camera, film and CarPlay share a layer. The number of the application in front, in HmiMain's application manager, tells the
camera: 11 to 13, as in CarPlay's camera guard. The hook finds the manager by its class; the bar only reads it. If it is not
found, the bar stays away from any video. **Not confirmed on a car.**

The hook replaces entry 8 (incoming message) in the vtables of a few of HmiMain's classes. It finds them by name, and only
takes those with the same base as `CPxyVehicle::CDippedBeam`. CarPlay does not hook these. HmiMain's own function always runs
first.

Seen on that CIC:

- HmiMain does not ask the car for the volume. The hook asks `CVolumeActual` to report changes, and again after a silence
  (the car may have slept). Then each step comes at once: one byte, 0 to 60, to three objects of the class.
- Pushing the volume knob sends nothing there. Mute is taken from HmiMain's connection table instead: connection 0x12, as in
  CarPlay's `hsct_resolve.h`. **Not confirmed on a car.** The table and two button classes are in the log to find out.
- The CIC writes files of its own to `/mnt/hbdebug/core` at a start, so the crash guard only looks at HmiMain's and the bar's.

## Build and test

Debian / Ubuntu: `gcc-sh4-linux-gnu g++-sh4-linux-gnu libc6-dev-sh4-cross qemu-user mksh`. No QNX SDK.

    python3 tools/build.py VERSION     # out/usb/ and out/volbar-VERSION.zip
    tests/run.sh NEW_FOLDER            # about 40 s

The tests run the SH4 code under qemu against stand-ins for HmiMain and libgf, and the scripts under mksh.
Stick, switches and logs: [installer/README.txt](installer/README.txt).
