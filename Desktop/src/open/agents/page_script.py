"""Writes page.js into a C++ header."""

import json
import sys

source, target = sys.argv[1:]
with open(source, encoding="utf-8") as script:
    text = script.read()
# Short pieces, because MSVC limits the length of one literal.
lines = "\n".join("    " + json.dumps(line) for line in text.splitlines(True))
with open(target, "w", encoding="utf-8") as header:
    header.write(
        "// Made from open/agent/page.js.\n"
        "inline constexpr char kPageScript[] =\n" + lines + ";\n")
