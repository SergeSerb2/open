#!/bin/sh
# Render the UI plates with headless Chrome and a throwaway profile. Usage: shoot.sh <asset-dir>
set -e
d=$(cd "$1" && pwd); h=$(cd "$(dirname "$0")" && pwd)
c="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
p=$(mktemp -d); cp "$h/ui.html" "$d/ui.html"
for w in 1 2 3 4 5; do for part in full side page; do
  "$c" --headless=new --user-data-dir="$p" --no-first-run --disable-extensions --allow-file-access-from-files --hide-scrollbars --force-device-scale-factor=2 \
    --default-background-color=00000000 --window-size=1440,1100 --virtual-time-budget=2000 --screenshot="$d/ui-$w-$part.png" "file://$d/ui.html?w=$w&part=$part" 2>/dev/null
  ffmpeg -v error -y -i "$d/ui-$w-$part.png" -vf crop=2880:1800:0:0 "$d/c.png" && mv "$d/c.png" "$d/ui-$w-$part.png"
done; done
cp "$h/letters.html" "$d/"
"$c" --headless=new --user-data-dir="$p" --no-first-run --allow-file-access-from-files --default-background-color=00000000 --window-size=1500,600 --virtual-time-budget=2000 --screenshot="$d/c.png" "file://$d/letters.html" 2>/dev/null
ffmpeg -v error -y -i "$d/c.png" -vf crop=1500:480:0:0 "$d/letters.png"; rm "$d/c.png"
cp "$h/hud.html" "$d/"
hud() { "$c" --headless=new --user-data-dir="$p" --no-first-run --allow-file-access-from-files --force-device-scale-factor=2 --default-background-color=00000000 --window-size=1280,900 --virtual-time-budget=2000 --screenshot="$d/c.png" "file://$d/hud.html?l=$2&c=$3" 2>/dev/null; ffmpeg -v error -y -i "$d/c.png" -vf crop=2560:1440:0:0 "$d/hud-$1.png"; rm "$d/c.png"; }
hud 1 "2%20of%207|Colors" fff6e4; hud 2 "5%20of%207|Essentials" "fff6e4&r=2a1712"; hud 3 "2%20of%207|Colors" fff6e4; hud 4 "2%20of%207|Colors" 4a1d10; hud 5 "1%20of%207|Bring%20your%20tabs" fff1dc
rm -rf "$p"
