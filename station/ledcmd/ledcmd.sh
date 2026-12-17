#!/system/bin/sh
# ledcmd: локальные команды для Алисы -> LED-экран 25x16 (fb4, монохромный белый)
#  «покажи сердце» -> статичное сердце ~5 c
#  «потряси»       -> анимация bikini: 60 кадров x 20 мс, 3 цикла (3.6 c)

DIR=/data/root/ledcmd
FRAME=$DIR/heart.bin
PLAYER=$DIR/bikini/ledplay
LOG=$DIR/ledcmd.log
FB=/dev/graphics/fb4
SAVED=$DIR/clock_saved.bin
LOCK=$DIR/showing.lock

sync_fb() { : > "$FB"; }   # open()+close() builtin -> lp_fb_release -> lp_fb_sync (без fork, быстро)

show_heart() {
  echo "$(date '+%F %T') heart start" >> "$LOG"
  i=0
  while [ "$i" -lt 50 ]; do
    dd if="$FRAME" of="$FB" bs=1200 count=1 2>/dev/null
    sync_fb
    sleep 0.1
    i=$((i+1))
  done
  echo "$(date '+%F %T') heart end" >> "$LOG"
  rm -f "$LOCK"
}

show_bikini() {
  trap 'rm -f "$LOCK"' EXIT
  APP=$(pidof com.yandex.io.sdk 2>/dev/null)
  APP=${APP%% *}
  echo "$(date '+%F %T') bikini start app=$APP" >> "$LOG"
  # ledplay manages the SDK pause, frame sync, restoration and emergency resume.
  "$PLAYER" "$APP" --verify >> "$LOG" 2>&1
  rc=$?
  echo "$(date '+%F %T') bikini end rc=$rc" >> "$LOG"
  trap - EXIT
  rm -f "$LOCK"
}

do_fast() {
  m="$1"
  APP=$(pidof com.yandex.io.sdk 2>/dev/null | awk '{print $1}')
  VP=$(pidof com.yandex.tv.webplayer 2>/dev/null | awk '{print $1}')
  echo "$(date '+%F %T') $m fast start app=$APP vp=$VP" >> "$LOG"
  dd if="$FB" of="$SAVED" bs=1200 count=1 2>/dev/null
  if [ -n "$VP" ]; then kill -19 "$VP" 2>/dev/null; fi
  if [ -n "$APP" ]; then kill -19 "$APP" 2>/dev/null; fi
  sleep 0.2
  show_heart
  dd if="$SAVED" of="$FB" bs=1200 count=1 2>/dev/null
  sync_fb
  if [ -n "$APP" ]; then kill -18 "$APP" 2>/dev/null; fi
  if [ -n "$VP" ]; then kill -18 "$VP" 2>/dev/null; fi
  echo "$(date '+%F %T') $m fast done" >> "$LOG"
  rm -f "$LOCK"
}

PIDF=$DIR/pid
if [ -f "$PIDF" ]; then
  old=$(cat "$PIDF" 2>/dev/null)
  if [ -n "$old" ] && kill -0 "$old" 2>/dev/null && tr '\0' ' ' < "/proc/$old/cmdline" 2>/dev/null | grep -q ledcmd; then
    exit 0
  fi
fi
echo $$ > "$PIDF"

logcat -b main -s quark-native -v brief -T 1 | while IFS= read -r line; do
  case "$line" in
    *"onRequestStateChanged: LISTENING, recognizedPhrase="*)
      case "$line" in
        *"потряси"*|*"Потряси"*)
          echo "$(date '+%F %T') ARMED bikini: $line" >> "$LOG"
          if ( set -C; : > "$LOCK" ) 2>/dev/null; then
            ( show_bikini ) &
          else
            echo "$(date '+%F %T') BUSY lock exists, skip" >> "$LOG"
          fi
          ;;
        *"покажи серд"*|*"Покажи серд"*)
          echo "$(date '+%F %T') ARMED heart: $line" >> "$LOG"
          if [ -e "$LOCK" ]; then
            echo "$(date '+%F %T') BUSY lock exists, skip" >> "$LOG"
          else
            touch "$LOCK"
            ( do_fast heart ) &
          fi
          ;;
      esac
      ;;
  esac
done
