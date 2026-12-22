# Zen import checks

These tools run Open's Zen reader (`Desktop/src/open/zen_profile.cc`) on a machine without a Chromium build.

1. `make_profile.py` starts a real Zen under Xvfb with a disposable profile and saves the files that it wrote. It needs the environment of `Desktop/tools/zen-capture`.
2. `host/build.sh` compiles the unchanged product files against `host/shim.h`, which stands in for `//base`, `//sql` and `//url`.
3. `check.py` runs the reader on those files and on damaged and hostile copies.

```sh
python make_profile.py --zen ZEN_DIR --out /tmp/zen
python make_profile.py --zen ZEN_DIR --out /tmp/zen-big --tabs 1000 --history 100000
host/build.sh /tmp/reader -O2 -g -fsanitize=address,undefined
python check.py /tmp/reader /tmp/zen/running /tmp/zen/closed
```

The shim does not prove Chromium's JSON reader, SQL wrapper or URL parser. The browser scenario covers those: `Desktop/tests/e2e/zen_import_flows.py`.
