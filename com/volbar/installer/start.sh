#!/bin/ksh
# Started by VolBar.so inside HmiMain at every start of the CIC. Decides whether the hook may be loaded, starts the bar.
# state/starting: a start under way. Found at the next start, that one did not finish (switched off early, or a crash):
# tried once more (state/retry), then held off (state/held) until the stick installs again. A new crash dump of the CIC
# since the last start holds it off at once.
PATH=/bin:/usr/bin:/sbin:/usr/sbin:/proc/boot:/mnt/EFS_RO/bin:/mnt/EFS_RO/usr/bin:/mnt/EFS_RO/opt/bin
[ -n "$VB_ROOT" ] || LD_LIBRARY_PATH=/usr/lib:/lib:/lib/dll:/proc/boot
export PATH LD_LIBRARY_PATH
R=$VB_ROOT
D=$R/mnt/hbdebug/volbar
ST=$D/state
GO=$R/tmp/volbar.go
PIDF=$R/tmp/volbar.pid
READY=$R/tmp/volbar.ready
SETTLE=${SETTLE:-5}
SLOW=${SLOW:-20}
LATE=${LATE:-15}
GOOD=${GOOD:-30}
exec </dev/null >>"$D/logs/start.log" 2>&1
trap "" HUP
rm -f "${GO:?}"
cores() { # HmiMain's and the bar's own dumps: the CIC writes other files there at every start. No dates: its clock is set late
    ls -l "$R/mnt/hbdebug/core" 2>/dev/null | while read A B C E SIZE M DAY T NAME; do
        case "$NAME" in HmiMain* | volbar*) echo "$SIZE $NAME" ;; esac
    done
}
new_core() { [ -f "$ST/cores" ] && [ "$(cores)" != "$(cat "$ST/cores")" ]; }
finished() { rm -f "${ST:?}/starting" "${ST:?}/retry"; }
hold() {
    echo "HELD: $*"
    : >"$ST/held"
    finished
    sync
    exit 0
}
echo "== start"
[ -f "$D/off" ] && { echo "off"; exit 0; }
[ -f "$ST/held" ] && { echo "held off since an earlier start: install again from the stick"; exit 0; }
new_core && hold "a new crash dump since the last start"
if [ -f "$ST/starting" ]; then
    [ -f "$ST/retry" ] && hold "two starts did not finish"
    echo "the last start did not finish: once more, slower"
    : >"$ST/retry"
    SETTLE=$SLOW
fi
cores >"$ST/cores"
: >"$ST/starting"
sync
sleep "$SETTLE"
stick_off() { [ -f "$R/fs/usb0/VOLBAR.OFF" ] || [ -f "$R/fs/usb0/VOLBAR.OFF.txt" ]; }
stick_off && { finished; echo "off by the stick (VOLBAR.OFF)"; exit 0; }
[ -f "$PIDF" ] && kill "$(cat "$PIDF")" 2>/dev/null
rm -f "${READY:?}"
"$D/volbar" </dev/null >/dev/null 2>&1 &
P=$!
echo $P >"$PIDF"
for N in 1 2 3 4 5 6 7 8 9 10; do
    sleep 1
    kill -0 $P 2>/dev/null || hold "the bar ended at once"
    [ -f "$READY" ] && break
done
[ -f "$READY" ] || { kill $P; finished; echo "the bar was not ready after 10 s: not at this start"; exit 0; }
: >"$GO"
echo "hook allowed"
sleep "$LATE"
# a stick may come up later than the bar
stick_off && { kill $P; finished; echo "off by the stick (VOLBAR.OFF)"; exit 0; }
kill -0 $P 2>/dev/null || hold "the bar ended"
sleep "$GOOD"
new_core && hold "a crash dump after the start"
finished
echo "start was fine"
sync
exit 0
