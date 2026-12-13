"""The build-tree skip: what exactly does it match, and does the separator make it platform-specific?"""
import io
import re

text = io.open("projv_harness/core/store/snapshot.cpp", encoding="utf-8").read()
for m in re.finditer(r"(build|cmake-build)", text):
    start = max(0, m.start() - 400)
    print("...", text[start:m.start() + 400].replace("\n", "\n   "))
    print("=" * 70)
    break

# every line mentioning build
print("lines mentioning build:")
for i, line in enumerate(text.splitlines(), 1):
    if "build" in line.lower():
        print("  %4d %s" % (i, line.rstrip()))
