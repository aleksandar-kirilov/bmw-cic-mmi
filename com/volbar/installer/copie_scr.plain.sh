#!/bin/ksh
# Volume bar test stick for the BMW CIC HIGH (encoded as /fs/usb0/copie_scr.sh). Needs the CarPlay plugin of bmw-cic-mmi
# (its dspload compares files and restarts the CIC); CarPlay's own files are not touched.
#   Always: the logs, CIC -> VBLOGS/<n>/ on the stick.
#   File UNINSTALL (or UNINSTALL.txt) on the stick: removes everything. Otherwise installs what is different.
#   VOLBAR/set/: off, demo.on, carplay.dark, max.txt. As the stick says: one that is not there is removed.
# Report: VOLBAR.TXT. Restarts the CIC once, only if something changed.
[ -n "$VB_ROOT" ] || PATH=/bin:/usr/bin:/sbin:/usr/sbin:/opt/bin:/mnt/EFS_RO/opt/bin:/mnt/EFS_RO/bin:/proc/boot
export PATH
umask 022
R=$VB_ROOT
USB=$R/fs/usb0
PAY=$USB/VOLBAR
D=$R/mnt/hbdebug/volbar
FLASH=$R/mnt/EFS_RO
PLUG=$FLASH/Hmi/data/ro/Plugins
P=$PLUG/VBR
V=$R/tmp/vb_helper
MARGIN_KB=128
[ -d "$PAY" ] || exit 0
echo "Volume bar @VERSION@" >"$USB/VOLBAR.TXT" || exit 80
exec >>"$USB/VOLBAR.TXT" 2>&1
CHANGED=0
PHONE=
end() { # end CODE TEXT
    echo "$2"
    sync
    if [ "$CHANGED" = 1 ]; then
        echo "RESTARTING"
        sync
        "$V" sysreboot
    fi
    exit "$1"
}
ours() { grep "<name>VolBar</name>" "$P/VolBar.manifest" >/dev/null 2>&1; }
flash_rw() { sync; mount -uw "$FLASH" || mount -u -w /dev/fs0p3 "$FLASH"; }
flash_ro() { sync; mount -ur "$FLASH" || mount -u -r /dev/fs0p3 "$FLASH"; sync; }
same() { [ -f "$2" ] && "$V" verify "$1" "$2" >/dev/null; }
put() { # put SRC DST MODE: only if different, checked before it takes the old one's place
    same "$1" "$2" && return 0
    cp "$1" "$2.new" && same "$1" "$2.new" && chmod "$3" "$2.new" && mv -f "$2.new" "$2" && same "$1" "$2" || {
        echo "FAILED $2"
        rm -f "${2:?}.new"
        return 1
    }
    echo "INSTALLED $2"
    CHANGED=1
}

cp "$R/mnt/hbdebug/cpl/dspload" "$V" && chmod 755 "$V" && "$V" verify "$V" "$R/mnt/hbdebug/cpl/dspload" ||
    end 81 "STOPPED: the CarPlay plugin (cpl/dspload) is not there, nothing changed"

if [ -d "$D/logs" ]; then
    [ -d "$USB/VBLOGS" ] || mkdir "$USB/VBLOGS"
    for N in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30; do
        [ -d "$USB/VBLOGS/$N" ] && continue
        L=$USB/VBLOGS/$N
        mkdir "$L"
        for F in "$D"/logs/* "$D/learned.txt"; do [ -f "$F" ] && cp "$F" "$L/"; done
        ls -l "$D" "$D/state" "$R/mnt/hbdebug/core" >"$L/files.txt" 2>&1
        sloginfo >"$L/slog.txt" 2>&1
        echo "LOGS VBLOGS/$N"
        PHONE=$L/iphone.txt
        break
    done
fi

if [ -f "$USB/UNINSTALL" ] || [ -f "$USB/UNINSTALL.txt" ]; then
    [ -d "$D" ] && : >"$D/off"
    if [ -d "$P" ]; then
        [ -f "$P/VolBar.manifest" ] && { ours || end 82 "STOPPED: Plugins/VBR is not ours"; }
        flash_rw || end 83 "STOPPED: the flash cannot be written (the bar is off)"
        for F in manifest xml so; do rm -f "${P:?}/VolBar.$F" "${P:?}/VolBar.$F.new"; done
        rmdir "$P"
        flash_ro
        [ -f "$P/VolBar.manifest" ] && end 84 "STOPPED: the plugin could not be removed (the bar is off)"
        CHANGED=1
    fi
    if [ -d "$D" ]; then
        # by name, one folder at a time: nothing else is ever in reach
        for F in start.log hook.log bar.log bar.log.1 bar.log.2 bar.log.3 bar.log.4 bar.log.5; do rm -f "${D:?}/logs/$F"; done
        for F in held starting retry cores ask.run light.run; do rm -f "${D:?}/state/$F"; done
        for F in volbar libvolhook.so start.sh learned.txt demo.on carplay.dark max.txt off; do rm -f "${D:?}/$F"; done
        rmdir "$D/logs" "$D/state" "$D"
        CHANGED=1
    fi
    end 0 "UNINSTALLED"
fi

for F in volbar libvolhook.so start.sh VolBar.so VolBar.xml VolBar.manifest; do
    [ -f "$PAY/$F" ] || end 85 "STOPPED: VOLBAR/$F is not on the stick, nothing changed"
done
[ -d "$PLUG" ] || end 86 "STOPPED: no plugin folder on this CIC"
[ -f "$P/VolBar.manifest" ] && { ours || end 82 "STOPPED: Plugins/VBR is not ours"; }
WRITE=
for F in VolBar.so VolBar.xml VolBar.manifest; do same "$PAY/$F" "$P/$F" || WRITE="$WRITE $F"; done
if [ -n "$WRITE" ]; then
    FREE=
    LAST=
    for W in $(df -k "$PLUG" 2>/dev/null); do
        case "$W" in *%) case "$LAST" in '' | *[!0-9]*) ;; *) [ -z "$FREE" ] && FREE=$LAST ;; esac ;; esac
        LAST=$W
    done
    echo "FLASH_FREE_KB ${FREE:-unknown}"
    [ -n "$FREE" ] && [ "$FREE" -ge "$MARGIN_KB" ] || end 87 "STOPPED: less than $MARGIN_KB KB free on the flash, nothing changed"
fi
for F in "$D" "$D/state" "$D/logs"; do [ -d "$F" ] || mkdir "$F" || end 88 "STOPPED: cannot make $F"; done
# off while files are exchanged: a cut here must not start half an install
[ -f "$D/off" ] || : >"$D/off"
for F in volbar libvolhook.so start.sh; do put "$PAY/$F" "$D/$F" 755 || end 89 "STOPPED: the bar stays off"; done
[ -f "$D/state/held" ] && CHANGED=1
if [ "$CHANGED" = 1 ] || [ -n "$WRITE" ]; then # not otherwise: a start may be under way (start.sh)
    for F in held starting retry cores ask.run light.run; do rm -f "${D:?}/state/$F"; done
fi
if [ -n "$WRITE" ]; then
    flash_rw || end 83 "STOPPED: the flash cannot be written, the bar stays off"
    OK=1
    [ -d "$P" ] || mkdir "$P" || OK=0
    for F in VolBar.so VolBar.xml VolBar.manifest; do [ "$OK" = 1 ] && { put "$PAY/$F" "$P/$F" 555 || OK=0; }; done
    [ "$OK" = 1 ] || rm -f "${P:?}/VolBar.manifest"
    flash_ro
    [ "$OK" = 1 ] || end 90 "STOPPED: the plugin was not written, the bar stays off"
fi
for F in demo.on carplay.dark max.txt; do
    if [ -f "$PAY/set/$F" ]; then
        put "$PAY/set/$F" "$D/$F" 644
    elif [ -f "$D/$F" ]; then
        rm -f "${D:?}/$F"
        CHANGED=1
    fi
done
if [ -f "$PAY/set/off" ]; then echo "THE BAR IS OFF (VOLBAR/set/off)"; else rm -f "${D:?}/off"; fi
ls -l "$P" "$D"
sync
# last, when all is installed: what the iPhone told CarPlay, if CarPlay's own log is there. Never waited for long
C=$R/mnt/hbdebug/cpl/logs/cicplay.log
if [ -n "$PHONE" ] && [ -f "$C" ]; then
    echo "READING CARPLAY'S LOG"
    "$D/volbar" -p "$C" "$PHONE" </dev/null >/dev/null 2>&1 &
    P=$!
    for N in ${PHONE_WAIT:-1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25}; do
        kill -0 $P 2>/dev/null || break
        sleep 1
    done
    kill $P 2>/dev/null && echo "NOT FINISHED"
fi
end 0 "DONE"
