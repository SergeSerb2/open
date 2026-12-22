#!/bin/sh
# Pictures of the real sidebar page on a Mac, with the system font. shoot-day.sh <ssh host> <out dir>
# Writes <out>/<name>.png at 2x. Each line of the list: name, window size, query.
set -e
HERE=$(cd "$(dirname "$0")/../../.." && pwd)
R=/tmp/open-lift-day
ssh "$1" "rm -rf $R; mkdir -p $R/out"
(cd "$HERE/Desktop/webui" && tar cf - sidebar/*.css sidebar/*.js sidebar/*.html) | ssh "$1" "tar xf - -C $R"
{
for t in light dark; do for b in none lift; do for s in left right; do
  echo "$t-$b-$s 560,720 state=lift&theme=$t&brand=$b&side=$s"
done; done; done
for t in light dark; do for b in none lift; do echo "default-$t-$b 420,420 state=pinned&theme=$t&brand=$b"; done; done
} | ssh "$1" "cat > $R/list; cd $R; shot() { \
  '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome' --headless=new --use-mock-keychain --no-first-run --allow-file-access-from-files --hide-scrollbars --force-color-profile=srgb --user-data-dir=$R/p-\$1 --window-size=\$2 --force-device-scale-factor=2 --virtual-time-budget=2500 --run-all-compositor-stages-before-draw --screenshot=$R/out/\$1.png \"file://$R/sidebar/demo.html?\$3\" >/dev/null 2>&1; }
n=0; while read -r a b c; do shot \"\$a\" \"\$b\" \"\$c\" & n=\$((n+1)); [ \$((n%4)) = 0 ] && wait; done < list; wait"
mkdir -p "$2"
ssh "$1" "cd $R/out && tar cf - *.png; rm -rf $R" | tar xf - -C "$2"
