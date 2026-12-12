#!/bin/bash
# End-to-end test: lock an Xvfb screen and unlock it again. Needs root in a
# throwaway container, as it sets the password of the current user and writes
# /etc/pam.d/i3lock. Usage: smoke.sh <i3lock binary> <output dir> [mlock]
set -eu
trap 'echo "smoke.sh: command failed at line $LINENO: $BASH_COMMAND" >&2' ERR

[ -f /.dockerenv ] || { echo "refusing to run outside of a container" >&2; exit 1; }

bin=$(realpath "$1")
mkdir -p "$2"
out=$(realpath "$2")
check_mlock=${3:-}
password=i3locktest
echo "$(id -un):$password" | chpasswd
echo "auth required pam_unix.so" > /etc/pam.d/i3lock

export DISPLAY=:99 LANG=C.UTF-8 ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1
unset WAYLAND_DISPLAY
Xvfb "$DISPLAY" -screen 0 1280x720x24 >"$out/xvfb.log" 2>&1 &
xvfb=$!
trap 'kill $xvfb 2>/dev/null || true; cat "$out"/i3lock*.log || true' EXIT
sleep 2
xdotool getmouselocation >/dev/null || {
    cat "$out/xvfb.log" >&2
    exit 1
}

convert -size 1280x720 gradient:'#1e2a4a-#c0605a' -fill white -draw 'rectangle 120,100 620,430' \
    -fill '#2a9d8f' -draw 'rectangle 560,300 1160,640' -fill black -font DejaVu-Sans -pointsize 40 \
    -annotate +150+180 'secret document' "$out/desktop.png"
# A borderless fullscreen window stands in for the user's desktop.
feh -x -g 1280x720+0+0 "$out/desktop.png" &
sleep 2

fail() {
    echo "FAIL: $*" >&2
    exit 1
}

alive() {
    kill -0 "$1" 2>/dev/null && [ "$(awk '{print $3}' "/proc/$1/stat")" != Z ]
}

wait_gone() {
    for _ in $(seq 100); do
        alive "$1" || return 0
        sleep 0.1
    done
    return 1
}

cpu_ticks() {
    awk '{print $14 + $15}' "/proc/$1/stat"
}

enter() {
    xdotool type --delay 50 "$1"
    xdotool key Return
}

# What the screen really shows before locking.
import -window root "$out/before.png"
samples() {
    convert "$1" -format '(108,300)=%[pixel:p{108,300}] (132,300)=%[pixel:p{132,300}] (60,300)=%[pixel:p{60,300}] (370,300)=%[pixel:p{370,300}] (900,500)=%[pixel:p{900,500}] (640,60)=%[pixel:p{640,60}]\n' info:
}
echo "before lock: $(samples "$out/before.png")"

# 1: foreground, with a sleep lock fd as passed by xss-lock
exec 9>"$out/sleep.lock"
XSS_SLEEP_LOCK_FD=9 "$bin" -n -f -k --debug 2>"$out/i3lock-nofork.log" &
pid=$!
exec 9>&-
sleep 3
alive "$pid" || fail "i3lock did not start"
[ ! -e "/proc/$pid/fd/9" ] || fail "sleep lock fd still open with --nofork"
import -window root "$out/locked.png"
echo "locked:      $(samples "$out/locked.png")"

# The left edge of the white rectangle must be soft on the locked screen.
contrast() {
    convert "$1" -crop 24x24+108+300 +repage -colorspace Gray -format '%[fx:int(1000*standard_deviation)]' info:
}
sharp=$(contrast "$out/before.png")
soft=$(contrast "$out/locked.png")
echo "edge contrast: desktop $sharp, locked $soft"
[ "$sharp" -ge 150 ] || fail "test desktop has no sharp edge"
level=$(convert "$out/locked.png" -crop 400x200+120+430 +repage -colorspace Gray -format '%[fx:int(1000*mean)]' info:)
echo "brightness of the locked screen: $level"
[ "$level" -ge 40 ] || fail "the desktop does not show through the blur"
[ "$((soft * 3))" -lt "$sharp" ] || fail "background is not blurred"

before=$(cpu_ticks "$pid")
sleep 5
used=$(($(cpu_ticks "$pid") - before))
echo "idle CPU ticks in 5s: $used"
[ "$used" -le 25 ] || fail "too much CPU while idle"

xdotool type --delay 50 abc
xdotool key BackSpace
sleep 0.1
import -window root "$out/typing.png"
differing=$(compare -metric AE -fuzz 5% \
    \( "$out/locked.png" -crop 200x200+540+260 +repage \) \
    \( "$out/typing.png" -crop 200x200+540+260 +repage \) null: 2>&1 || true)
echo "indicator pixels changed: $differing"
[ "${differing%%[ .e]*}" != 0 ] || fail "unlock indicator did not appear"
xdotool key Escape

enter wrongpassword
# The box shakes for about half a second, so the area around it must change from
# frame to frame while the wrong password is being shown.
# PAM waits a moment after a wrong password, so keep looking for a few seconds.
end=$((SECONDS + 6))
hashes=$(while [ "$SECONDS" -lt "$end" ]; do
    import -window root -crop 260x200+510+260 +repage png:- | md5sum
done | sort -u | wc -l)
echo "different frames while a wrong password is shown: $hashes"
[ "$hashes" -ge 4 ] || fail "the box did not shake"
alive "$pid" || fail "a wrong password unlocked the screen"
import -window root "$out/after-wrong.png"
sleep 1

enter "$password"
wait_gone "$pid" || fail "the correct password did not unlock"
wait "$pid" || fail "i3lock exited with an error"

# 2: daemonizing, the default
"$bin" --blur=12 2>"$out/i3lock-fork.log" || fail "i3lock did not daemonize"
sleep 2
# The process which holds the password is the one that is not waiting in the
# window-raising loop, so check all of them.
pids=$(pgrep -x "$(basename "$bin")") || fail "no daemon left"
if [ -n "$check_mlock" ]; then
    locked=0
    for p in $pids; do
        kb=$(awk '/^VmLck/ {print $2}' "/proc/$p/status")
        if [ "${kb:-0}" -gt 0 ]; then
            locked=1
        fi
    done
    [ "$locked" = 1 ] || fail "password memory is not locked after daemonizing"
fi
enter "$password"
for p in $pids; do
    wait_gone "$p" || fail "daemon $p still running after unlock"
done

# 3: other backgrounds
for args in "--clock-width=250" "-c 000000 --no-clock" "-i $out/desktop.png -B" "-i $out/desktop.png -t --no-blur -u"; do
    # shellcheck disable=SC2086
    "$bin" -n $args 2>>"$out/i3lock-options.log" &
    pid=$!
    sleep 2
    alive "$pid" || fail "i3lock $args did not start"
    enter "$password"
    wait_gone "$pid" || fail "i3lock $args did not unlock"
    wait "$pid" || fail "i3lock $args exited with an error"
done

if grep -E 'could not blur|ERROR: AddressSanitizer|runtime error:' "$out"/i3lock*.log; then
    fail "blur or sanitizer errors"
fi
echo "smoke test passed"
