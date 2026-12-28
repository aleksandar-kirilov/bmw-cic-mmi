# Volume bar (test version)

Shows the volume on the CIC HIGH's screen for 3 seconds after it changes: over the iDrive menus, films and CarPlay,
but not over a camera or PDC. Made for
2026.12.16; CarPlay's files are not changed.

**State:** vb3 showed the bar over the iDrive menus, a film and CarPlay on one CIC HIGH, and stayed away under the camera;
vb4 showed mute, vb6 the earlier start. The dark look over CarPlay, the record of the car's lights and vb7's bar at the ends
of the scale are only tested here.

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
found, the bar stays away from any video.

The hook replaces entry 8 (incoming message) in the vtables of a few of HmiMain's classes. It finds them by name, and only
takes those with the same base as `CPxyVehicle::CDippedBeam`. CarPlay does not hook these. HmiMain's own function always runs
first.

Seen on that CIC:

- HmiMain does not ask the car for the volume. The hook asks `CVolumeActual` to report changes, and again after a silence
  (the car may have slept). Then each step comes at once: one byte, 0 to 60, to three objects of the class.
- Turned on at 0 or at 60, the car sends the same value again. The bar shows it then (from vb7 on, not yet seen in a car).
- Pushing the volume knob sends nothing there, but HmiMain's connection table then lists connection 0x08 next to the source,
  until the mute ends: 9 times in one drive, for 0.7 to 5.6 s, with the radio and with CarPlay, and never at a change of the
  source. Connection 0x12, which CarPlay's `hsct_resolve.h` calls mute, was not listed once.
- The CIC writes files of its own to `/mnt/hbdebug/core` at a start, so the crash guard only looks at HmiMain's and the bar's.

## Light or dark CarPlay

CarPlay 2026.12.16 can tell the iPhone day or night (`setNightMode`), but never does, and knows no message from the iPhone
about its look. So the bar is light there unless `carplay.dark` is set. To find a value of the car that means night, vb6 only
records `CDippedBeam`, `CDimmer` and `CLCDLuminance` in `bar.log`. Those that do not come unasked within 10 s are asked for
once, as the volume is, with a mark of their own (`state/light.run`): two bad ends, and they are not asked any more. The
stick also brings the lines of CarPlay's log, if it is on, that show what the iPhone sent (`iphone.txt`): `volbar -p` picks
them out, after everything is installed. vb5 did that with `grep`, before installing, and on a CIC it was not through when
the stick was pulled, so vb5 was never installed.

## At a start

vb3 was ready 42 s after the CIC's clock began: 10 s until HmiMain loads the plugin, 20 s waiting, 6 s watching the new
process, 5 s searching HmiMain's memory. vb6 waits 5 s, goes on as soon as the bar has made its shared memory, and looks for
the build's name last. What may not be there so early (graphics, layers, `CVolumeActual`'s object, its connection) is tried
again every 1 to 2 s. After a start that did not finish the next one waits 20 s again.

## Build and test

Debian / Ubuntu: `gcc-sh4-linux-gnu g++-sh4-linux-gnu libc6-dev-sh4-cross qemu-user mksh`. No QNX SDK.

    python3 tools/build.py VERSION     # out/usb/ and out/volbar-VERSION.zip
    tests/run.sh NEW_FOLDER            # about 40 s

The tests run the SH4 code under qemu against stand-ins for HmiMain and libgf, and the scripts under mksh.
Stick, switches and logs: [installer/README.txt](installer/README.txt).
