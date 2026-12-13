"""Read the undo path in snapshot.cpp: where can it return ok=false with nothing restored?"""
import io
import re

text = io.open("projv_harness/core/store/snapshot.cpp", encoding="utf-8").read()
i = text.find("Report undoLast")
print(text[i:i + 2600] if i >= 0 else "undoLast not found")

print("\n--- every 'return Report' in the file, with the lines before it:")
for m in re.finditer(r"Report\s+r;\n(?:.*\n){0,8}?\s*return r;", text):
    print(m.group(0)[:400])
    print("   ---")
