#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Renders the Software Center under Xvfb + xfwm4 (classic WM title bar) and
# saves PNG screenshots. Usage: tools/screenshot.sh <build-dir> <out-dir> [gtk-theme]
set -eu
BUILD=${1:-_build}
OUT=${2:-screenshots}
THEME=${3:-Clearlooks-Phenix}
WMTHEME=${WMTHEME:-Clearlooks}
DISPLAY_NUM=${DISPLAY_NUM:-:77}
SHOTS=${SHOTS:-all}
mkdir -p "$OUT"
TMP=$(mktemp -d)
mkdir -p "$TMP/config/gtk-3.0"
cat > "$TMP/config/gtk-3.0/settings.ini" <<EOF
[Settings]
gtk-theme-name=$THEME
gtk-icon-theme-name=elementary-xfce
gtk-font-name=Sans 10
gtk-menu-images=true
EOF
export XDG_CONFIG_HOME="$TMP/config"
Xvfb "$DISPLAY_NUM" -screen 0 1280x800x24 -nolisten tcp >/dev/null 2>&1 &
XVFB=$!
sleep 1
export DISPLAY="$DISPLAY_NUM"
eval "$(dbus-launch --sh-syntax)"
xfconf-query -c xfwm4 -p /general/theme -n -t string -s "$WMTHEME" 2>/dev/null || true
xfconf-query -c xfwm4 -p /general/title_font -n -t string -s "Sans Bold 9" 2>/dev/null || true
xfconf-query -c xfwm4 -p /general/use_compositing -n -t bool -s false 2>/dev/null || true
xfwm4 --compositor=off >/dev/null 2>&1 &
WM=$!
sleep 2

shot() {
  name=$1; shift
  case " $SHOTS " in *" all "*|*" $name "*) ;; *) return 0;; esac
  "$BUILD/lcos-software-center" --fresh-state --maximize "$@" >/dev/null 2>&1 &
  APP=$!
  sleep 3.5
  xdotool mousemove 1279 799 2>/dev/null || true
  sleep 0.3
  import -window root "$OUT/$name.png"
  kill "$APP" 2>/dev/null || true
  wait "$APP" 2>/dev/null || true
}

shot 01-home
shot 02-category-internet --show=cat:internet
shot 03-steam-detail --show=app:steam
shot 04-libreoffice-detail --show=app:libreoffice
shot 05-install-confirm --show=app:libreoffice --confirm=libreoffice
shot 06-install-progress --show=app:libreoffice --progress=libreoffice:0.62
shot 07-installed --show=installed
shot 08-ladybird-detail --show=app:ladybird

kill "$WM" "$XVFB" 2>/dev/null || true
kill "$DBUS_SESSION_BUS_PID" 2>/dev/null || true
rm -rf "$TMP"
