#!/bin/bash
# The hook, the bar and the scripts on this computer: SH4 code under qemu with stand-ins for HmiMain (hmi.cpp) and libgf
# (gf.c), the CIC's scripts under mksh in a folder of their own. usage: tests/run.sh WORKDIR (new or empty)
# Needs: gcc / g++-sh4-linux-gnu, libc6-dev-sh4-cross, qemu-user, mksh. About 40 s.
set -e
W=$(realpath -m "${1:?usage: run.sh WORKDIR}")
cd "$(dirname "$0")/.."
SRC=$PWD
mkdir -p "$W"
[ -z "$(ls -A "$W")" ] || { echo "$W is not empty"; exit 1; }
export QEMU_LD_PREFIX=/usr/sh4-linux-gnu
sh4-linux-gnu-g++ -m4 -ml -O1 -fPIC -no-pie -rdynamic -Wl,--hash-style=both -Wl,-z,norelro -Wl,-Ttext-segment=0x08040000 -o "$W/hmi" tests/hmi.cpp -ldl -lpthread
sh4-linux-gnu-gcc -m4 -ml -O2 -w -c tests/gf.c -o "$W/gf.o"

# car NAME SCENARIO GF_SCRIPT [FILE...]: one start of the CIC; FILE: files that are there already, as name=text
car() {
    local n=$1 s=$2 g=$3 d=$W/$1 f b
    shift 3
    mkdir -p "$d/logs" "$d/state" "$d/shots"
    for f; do echo "${f#*=}" >"$d/${f%%=*}"; done
    local F=(-m4 -ml -O2 -std=gnu99 -fno-strict-aliasing -ffreestanding -DVB_TEST -DVB_VERSION=\"test\" "-DVB_DIR=\"$d\""
        "-DVB_SHM=\"/vbtest.$$.$n\"" "-DVB_READY=\"$d/ready\"" "-DCARPLAY_ON=\"$d/route\"" -DASK_WATCH_S=2 -DLIGHT_WAIT_S=2)
    sh4-linux-gnu-gcc "${F[@]}" -fPIC -shared -o "$d/hook.so" src/volhook.c
    sh4-linux-gnu-gcc "${F[@]}" -c src/volbar.c -o "$d/vb.o"
    sh4-linux-gnu-gcc -o "$d/volbar" "$d/vb.o" "$W/gf.o" -lrt
    GF_SCRIPT=$g SHOTS=$d/shots qemu-sh4 "$d/volbar" 2>"$d/gf.txt" &
    b=$!
    sleep 6
    MARK=$d/state/ask.run timeout 60 qemu-sh4 "$W/hmi" "$d/hook.so" "$s" >"$d/hmi.txt" 2>&1 && echo ok >>"$d/hmi.txt" || true
    sleep 4
    kill -TERM $b; wait $b || true
}
bad=0
ok() { if eval "$2"; then echo "ok    $1"; else echo "FAIL  $1"; bad=1; fi; }
in_() { grep -q "$2" "$W/$1"; }
car plain 1 "" & car ask 2 "" & car flood 3 "" & car noask 2 "" "state/ask.run=2" & car once 2 "" "state/ask.run=1" & EARLY=1 car early 10 "" &
car light 1 "3000 video" "route=1" & car dark 1 "3000 video 14000 alloff" "route=1" "carplay.dark=1" &
car camera 7 "3000 video" & car small 1 "3000 video 3100 small" "route=1" & car steal 1 "11500 steal" &
car demo 1 "" "demo.on=1" & car again 1 "" "learned.txt=CVolumeActual 2 1" & NOKEY=1 car nokey 1 "" &
car mute 4 "" & car ends 12 "" "learned.txt=CVolumeActual 2 1" & car lights 11 "" & car nolights 11 "" "state/light.run=2" & car sleep 5 "" &
car film 6 "3000 video" & car reverse 8 "3000 video" & car cpcamera 7 "3000 video" "route=1" & car unknown 9 "3000 video" &

scripts() {
# ---------- the scripts ----------
B=$W/bin
mkdir -p "$B"
printf '#!/bin/sh\ncase $1 in verify) cmp -s "$2" "$3";; sysreboot) echo x >>"$VB_ROOT/rebooted";; esac\n' >"$B/dspload"
printf '#!/bin/sh\necho "$@" >>"$VB_ROOT/mounts"\n' >"$B/mount"
printf '#!/bin/sh\necho "/dev/fs0p3 40000 100 ${FREE_KB:-900}  97%% /mnt/EFS_RO"\n' >"$B/df"
printf '#!/bin/sh\necho slog\n' >"$B/sloginfo"
printf '#!/bin/sh\n[ "$1" = -p ] && { [ -f "$VB_ROOT/stuck" ] && exec sleep 60; echo x >"$3"; exit 0; }\n[ -f "$VB_ROOT/dead" ] && exit 1\n[ -f "$VB_ROOT/deaf" ] || : >"$VB_ROOT/tmp/volbar.ready"\nexec sleep 30\n' >"$B/fakebar"
chmod 755 "$B"/*
cic() { # cic NAME: a CIC with CarPlay and our stick
    C=$W/$1
    mkdir -p "$C/fs/usb0/VOLBAR/set" "$C/mnt/hbdebug/cpl" "$C/mnt/hbdebug/core" "$C/mnt/EFS_RO/Hmi/data/ro/Plugins/CPL" "$C/tmp"
    cp "$B/dspload" "$C/mnt/hbdebug/cpl/"
    echo cpl >"$C/mnt/EFS_RO/Hmi/data/ro/Plugins/CPL/CPPlugin.so"
    for f in start.sh VolBar.xml VolBar.manifest; do cp installer/$f "$C/fs/usb0/VOLBAR/"; done
    for f in VolBar.so libvolhook.so; do echo $f >"$C/fs/usb0/VOLBAR/$f"; done
    cp "$B/fakebar" "$C/fs/usb0/VOLBAR/volbar"
    H=$C/mnt/hbdebug/volbar PL=$C/mnt/EFS_RO/Hmi/data/ro/Plugins/VBR
}
stick() { VB_ROOT=$C PATH=$B:$PATH mksh installer/copie_scr.plain.sh; }
begin() { VB_ROOT=$C SETTLE=0 SLOW=0 LATE=${LATE:-0} GOOD=${1:-1} mksh "$H/start.sh"; }
boots() { [ -f "$C/rebooted" ] && wc -l <"$C/rebooted" || echo 0; }
cic a
ok "install" "stick && [ -f $PL/VolBar.so ] && [ -f $H/volbar ] && [ ! -f $H/off ] && [ \$(boots) = 1 ]"
ok "flash read only again" "tail -1 $C/mounts | grep -q -- -ur"
ok "the same stick again: nothing to do, no restart" "stick && [ \$(boots) = 1 ]"
ok "a good start" "begin && [ -f $C/tmp/volbar.go ] && [ ! -f $H/state/starting ] && [ ! -f $H/state/held ]"
echo old >"$C/mnt/hbdebug/core/HmiMain.core"; begin; stick; begin
begin 4 & P=$!; sleep 6
ok "the stick while a start is under way: that start is still fine" "stick; wait $P; [ ! -f $H/state/held ] && begin && [ -f $C/tmp/volbar.go -o -f $C/dev/shmem/volbar.go ]"
stick; begin; touch -t 200801010000 "$C/mnt/hbdebug/core/HmiMain.core"
ok "the CIC's clock jumps: not taken for a crash" "begin; [ ! -f $H/state/held ]"
echo "$RANDOM$RANDOM more" >>"$C/mnt/hbdebug/core/CarmineRegisterDump.log"
ok "the CIC's own files there: not taken for a crash" "begin; [ ! -f $H/state/held ]"
(begin 30 & P=$!; sleep 7; kill $P) 2>/dev/null || true
ok "a start cut short is tried once more" "[ -f $H/state/starting ] && begin && [ ! -f $H/state/held ]"
: >"$H/state/starting"; : >"$H/state/retry"
ok "two in a row: held off" "begin; [ -f $H/state/held ] && [ ! -f $C/tmp/volbar.go ]"
ok "stays held off" "begin; [ ! -f $C/tmp/volbar.go ]"
ok "the stick starts it again and brings the logs" "stick && [ ! -f $H/state/held ] && [ -f $C/fs/usb0/VBLOGS/2/start.log ]"
mkdir -p "$C/mnt/hbdebug/cpl/logs"; echo x >"$C/mnt/hbdebug/cpl/logs/cicplay.log"
ok "CarPlay's log is read" "stick && ls $C/fs/usb0/VBLOGS/*/iphone.txt >/dev/null && tail -1 $C/fs/usb0/VOLBAR.TXT | grep -q DONE"
: >"$C/stuck"; echo other >"$C/fs/usb0/VOLBAR/libvolhook.so"
ok "CarPlay's log cannot be read to the end: installed and restarted all the same" "PHONE_WAIT=2 stick; grep -q 'NOT FINISHED' $C/fs/usb0/VOLBAR.TXT && tail -1 $C/fs/usb0/VOLBAR.TXT | grep -q RESTARTING && grep -q other $H/libvolhook.so"; rm "$C/stuck"
begin; echo newer >"$C/mnt/hbdebug/core/HmiMain.core"
ok "a new crash dump: held off at once" "begin; [ -f $H/state/held ] && [ ! -f $C/tmp/volbar.go ]"
stick
: >"$C/deaf"; ok "a bar that is never ready: no hook, not held off" "begin; [ ! -f $C/tmp/volbar.go ] && [ ! -f $H/state/held ] && [ ! -f $H/state/starting ]"; rm "$C/deaf"
(sleep 2; : >"$C/fs/usb0/VOLBAR.OFF") &
ok "VOLBAR.OFF on a stick that comes up late: the bar ends" "LATE=4 begin; ! kill -0 \$(cat $C/tmp/volbar.pid) 2>/dev/null && [ ! -f $H/state/held ] && [ ! -f $H/state/starting ]"; rm "$C/fs/usb0/VOLBAR.OFF"
: >"$C/dead"; ok "a bar that ends at once: held off" "begin; [ -f $H/state/held ] && [ ! -f $C/tmp/volbar.go ]"; rm "$C/dead"
: >"$C/fs/usb0/VOLBAR/set/off"
ok "off by the stick" "stick; begin; [ -f $H/off ] && [ ! -f $C/tmp/volbar.go ]"
: >"$C/fs/usb0/UNINSTALL.txt"
ok "uninstall leaves nothing, CarPlay untouched" "stick; [ ! -e $PL ] && [ ! -e $H ] && [ -f $C/mnt/EFS_RO/Hmi/data/ro/Plugins/CPL/CPPlugin.so ] && [ -f $C/mnt/hbdebug/cpl/dspload ]"
cic b
ok "too little flash: nothing changed" "! FREE_KB=100 stick; [ ! -e $PL ] && [ ! -e $H ] && [ \$(boots) = 0 ]"
cic c; mkdir -p "$PL"; echo "<name>Other</name>" >"$PL/VolBar.manifest"
ok "somebody else's folder is left alone" "! stick; [ ! -f $PL/VolBar.so ]"
cic d; mv "$C/mnt/hbdebug/cpl/dspload" "$C/x"
ok "without CarPlay: refused" "! stick; [ ! -e $H ]"
return $bad
}
scripts >"$W/scripts.txt" 2>"$W/scripts.err" & SP=$!
sr=0; wait $SP || sr=1
wait

for n in plain ask flood noask light dark camera small steal demo again nokey mute ends sleep lights nolights once early film reverse cpcamera unknown; do
    ok "$n: HmiMain got every message and every result" "in_ $n/hmi.txt '^ok'"
    ok "$n: nothing wrong on the screen's side, layer off, order back" "in_ $n/gf.txt 'end bad 0 .* on 0 0 1 0 0 0 [01] [01] order 0 6 1 3 4 5 7 2'"
    ok "$n: nothing but HmiMain's own memory was read" "! in_ $n/hmi.txt BAD"
done
python3 - "$W/cicplay.log" <<'P'
import sys
x = "   70.1 D airplay  event tx POST /command type=iAPSendMessage cseq=1 sent\n" + "   70.2 D cicplay  frame of some phone 1234567890 and more text of the usual length\n" * 99
with open(sys.argv[1], "w") as f:
    f.write("   1.0 I airplay  command type=tooOld params={}\n")
    for i in range(6000): f.write(x)
    f.write("   80.0 W airplay  command type=newOne params={a=%s}: no built-in\n" % ("z" * 3000))
    f.write('   80.1 I cicplay  phone command "newOne" x\n   80.2 D half a li')
P
ok "of a 50 MB CarPlay log: only what the iPhone sent, from its end" "timeout 60 qemu-sh4 $W/plain/volbar -p $W/cicplay.log $W/iphone.txt && [ \$(wc -l <$W/iphone.txt) = 3 ] && in_ iphone.txt 'type=newOne' && in_ iphone.txt 'phone command' && in_ iphone.txt 'kept 2' && [ \$(wc -c <$W/iphone.txt) -lt 1400 ]"
python3 - "$W/order.log" <<'P'
import sys
x = "   70.2 D cicplay  frame of some phone 1234567890 and more text of the usual length\n"
with open(sys.argv[1], "w") as f:
    for i in range(20000): f.write(x * 11 + "   %d.0 I airplay  command type=n%d params={}\n" % (i, i))
P
iphone() { cat "$W/order.txt" | grep -o 'type=n[0-9]*' | cut -c7- >"$W/order.n"; }
ok "every line of the phone once and in order, across the reader's blocks" "timeout 60 qemu-sh4 $W/plain/volbar -p $W/order.log $W/order.txt && iphone && awk 'NR > 1 && \$1 != last + 1 { bad = 1 } { last = \$1 } END { exit bad || last != 19999 || NR < 5000 }' $W/order.n"
sh4-linux-gnu-gcc -m4 -ml -O2 -std=gnu99 -ffreestanding -w -DVB_TEST -DPHONE_MS=1 -DVB_VERSION='"test"' "-DVB_DIR=\"$W/plain\"" -c src/volbar.c -o "$W/short.o"
sh4-linux-gnu-gcc -o "$W/short" "$W/short.o" "$W/gf.o" -lrt
ok "too little time: the newest are there" "timeout 60 qemu-sh4 $W/short -p $W/order.log $W/order.txt && iphone && [ \$(tail -1 $W/order.n) = 19999 ] && [ \$(wc -l <$W/order.n) -lt 5000 ]"
rm -f "$W/cicplay.log" "$W/order.log"
sh4-linux-gnu-gcc -m4 -ml -O1 -ffreestanding -fno-pic -no-pie -nostdlib -static -Wl,-e,_start -o "$W/entry" src/start.S tests/entry.c -lgcc
ok "the program's entry" "qemu-sh4 $W/entry a b; [ \$? = 42 ]"
ok "a class with another base is not hooked" "in_ plain/logs/hook.log 'CAudioMasterControl .*NOT hooked'"
ok "the build is in the log" "in_ plain/logs/hook.log 'HmiMain CIC_L6_9999'"
ok "learned and shown" "in_ plain/logs/bar.log 'learned: CVolumeActual byte 1' && in_ plain/logs/bar.log 'shown, layer 7' && in_ plain/logs/bar.log hidden"
ok "mute: the crossed loudspeaker, then the volume again; shown at once, not for other sources" "[ \$(grep -c '^[0-9]* muted$' $W/mute/logs/bar.log) = 1 ] && [ \$(grep -c 'not muted' $W/mute/logs/bar.log) = 2 ] && awk '/message Connections/ {t = \$5} /muted\$/ {n++; if (\$1 - t > 100) late++} END {exit n != 3 || late}' $W/mute/logs/bar.log"
ok "turned on at 0: shown again; the same value elsewhere: not" "[ \$(grep -c 'turned on at 0' $W/ends/logs/bar.log) = 2 ] && [ \$(grep -c ' shown' $W/ends/logs/bar.log) = 3 ] && ! in_ ends/logs/bar.log 'turned on at 5'"
ok "asked again after the car slept, and shown then" "in_ sleep/hmi.txt 'notified 2' && sed '1,/asked for changes, time 2/d' $W/sleep/logs/bar.log | grep -q shown"
ok "asked once, on HmiMain's thread, and shown then" "in_ ask/hmi.txt 'notified 1 marked 1 wrong thread 0' && in_ ask/logs/hook.log 'asking is over' && in_ ask/logs/bar.log 'shown' && [ ! -f $W/ask/state/ask.run ]"
ok "asked once more after one bad end" "in_ once/hmi.txt 'notified 1' && [ ! -f $W/once/state/ask.run ]"
ok "started before the graphics, the objects and the connection are there: works a little later" "in_ early/logs/bar.log 'no graphics yet' && in_ early/logs/bar.log 'layers not ready: 4' && [ \$(grep -c 'screen 1280 x 480' $W/early/logs/bar.log) = 1 ] && in_ early/logs/hook.log 'found 0' && in_ early/hmi.txt 'notified 1 marked 1 wrong thread 0' && in_ early/logs/bar.log shown"
ok "not asked again after two bad ends" "in_ noask/hmi.txt 'notified 0' && in_ noask/logs/hook.log 'ended badly'"
ok "500 messages at once: the last volume is right" "grep 'volume ' $W/flood/logs/bar.log | tail -1 | grep -q \" \$(sed -n 's/.*last volume //p' $W/flood/hmi.txt) of\""
ok "CarPlay, light" "in_ light/logs/bar.log 'screen: CarPlay' && ls $W/light/shots | grep -q _18"
ok "CarPlay, dark" "in_ dark/logs/bar.log 'screen: CarPlay' && ! cmp -s $W/dark/shots/003_18.ppm $W/light/shots/003_18.ppm"
ok "the car's lights: listed when they come, asked only if they do not, on HmiMain's thread, the bar works as before" "in_ lights/hmi.txt 'beam asked 1' && in_ lights/hmi.txt 'wrong thread 0' && in_ lights/logs/hook.log 'CDippedBeam asked, answer 1' && ! in_ lights/logs/hook.log 'CDimmer asked' && in_ lights/logs/hook.log 'about light: _ZTVN11CPxyVehicle7CDimmerE' && in_ lights/logs/bar.log 'message CDimmer .* len 1: 40' && in_ lights/logs/bar.log 'message CDippedBeam .* len 1: 01' && in_ lights/logs/bar.log shown && [ ! -f $W/lights/state/light.run ]"
ok "the lights are not asked again after two bad ends, the volume is" "in_ nolights/hmi.txt 'beam asked 0' && in_ nolights/hmi.txt 'notified 1' && in_ nolights/logs/bar.log shown"
ok "a film: shown, at the bottom" "in_ film/logs/bar.log 'screen: video, application 4' && in_ film/logs/bar.log shown && ls $W/film/shots | grep -q _404"
ok "a video window: shown" "in_ small/logs/bar.log 'screen: video' && in_ small/logs/bar.log shown"
ok "camera: never shown" "in_ camera/logs/bar.log 'camera or PDC, application 11' && ! in_ camera/logs/bar.log shown"
ok "camera from within CarPlay: never shown" "in_ cpcamera/logs/bar.log 'camera or PDC' && ! in_ cpcamera/logs/bar.log shown"
ok "the camera comes during a film: gone at once, and stays away" "in_ reverse/logs/bar.log 'hidden: camera' && [ \$(grep -c shown $W/reverse/logs/bar.log) = 1 ]"
ok "camera or film, not known which: never shown" "in_ unknown/logs/bar.log 'not known which, application -1' && ! in_ unknown/logs/bar.log shown"
ok "gives way when its layer is taken" "in_ steal/logs/bar.log 'taken by somebody' && in_ steal/logs/bar.log 'ours is layer 5'"
ok "demo" "in_ demo/logs/bar.log 'demo over'"
ok "learned at an earlier start: no learning, start value not shown" "! in_ again/logs/bar.log 'learned: CVolumeActual' && in_ again/logs/bar.log 'volume at the start 22'"
ok "goes on without clear corners" "in_ nokey/logs/bar.log 'refused: 22' && in_ nokey/logs/bar.log shown"
ok "asleep while hidden: 5 times shown, the screen asked about 40 times or less in between" "[ \$(sed -n 's/.*hidden \([0-9]*\) .*/\1/p' $W/plain/gf.txt) -le 40 ]"
cat "$W/scripts.txt"
[ $bad = 0 ] && [ $sr = 0 ]
