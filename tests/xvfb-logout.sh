#!/bin/sh
# Run only under xvfb-run. Never invoke a real session manager.
set -eu
binary=$1
root=$(mktemp -d)
pid=
cleanup() {
    if [ -n "$pid" ]; then
        kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    fi
    rm -rf -- "$root"
}
trap cleanup EXIT
export XDG_RUNTIME_DIR="$root"
export PATH="$root:$PATH"
unset BSPWM_SOCKET
cat >"$root/mock-logout" <<'MOCK'
#!/bin/sh
[ "$#" = 1 ] && [ "$1" = quit ] || exit 9
exit 42
MOCK
cat >"$root/notify-send" <<'MOCK'
#!/bin/sh
printf '%s\n' "$*" >>"$XDG_RUNTIME_DIR/notifications"
MOCK
chmod 700 "$root/mock-logout" "$root/notify-send"
for mode in direct confirmed; do
    confirm=
    if [ "$mode" = confirmed ]; then confirm=logout; fi
    cat >"$root/panel.conf" <<CONF
workspace_backend=ewmh
language=de
height=40
module_power=enabled
module_weather=disabled
module_tray=disabled
power_menu_mode=internal
power_actions=logout
power_confirm=$confirm
logout_command=mock-logout quit
CONF
    : >"$root/notifications"
    "$binary" --config "$root/panel.conf" >"$root/log" 2>&1 &
    pid=$!
    xdotool search --sync --onlyvisible --name '^sliverbar$' >/dev/null
    xdotool mousemove 1270 20 click 1
    sleep 0.3
    xdotool key Return
    if [ "$mode" = confirmed ]; then
        sleep 0.3
        test ! -s "$root/notifications"
        xdotool key Down Return
    fi
    n=0
    until grep -q 'Abmeldung fehlgeschlagen' "$root/notifications"; do
        n=$((n+1))
        if [ "$n" -gt 60 ]; then cat "$root/log"; exit 1; fi
        sleep 0.05
    done
    grep -q 'Logout command exited with status 42' "$root/log"
    kill "$pid"
    wait "$pid" || true
    pid=
done
