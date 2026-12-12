"""chat_anchor is pure geometry: it belongs in view/, where the engine test target can link it."""
import io
import os

os.replace("src/studio/chat_anchor.h", "src/view/chat_anchor.h")
os.replace("src/studio/chat_anchor.cpp", "src/view/chat_anchor.cpp")

def edit(path, pairs):
    raw = io.open(path, "rb").read()
    text = raw.decode("utf-8", "surrogateescape")
    crlf = "\r\n" in text
    text = text.replace("\r\n", "\n")
    for a, b in pairs:
        if a not in text:
            raise SystemExit(f"not found in {path}:\n{a[:120]}")
        text = text.replace(a, b)
    if crlf:
        text = text.replace("\n", "\r\n")
    io.open(path, "wb").write(text.encode("utf-8", "surrogateescape"))
    print("edited", path)

edit("src/view/chat_anchor.h", [('#pragma once', '#pragma once')])
edit("src/view/chat_anchor.cpp", [
    ('#include "studio/chat_anchor.h"', '#include "view/chat_anchor.h"'),
])
edit("tests/unit/test_chat_anchor.cpp", [
    ('#include "studio/chat_anchor.h"', '#include "view/chat_anchor.h"'),
])

# studio.cmake no longer owns it; view's list does.
edit("cmake/sources/studio.cmake", [
    ("    ${SRC_DIR}/studio/chat_anchor.cpp\n    ${SRC_DIR}/studio/chat_anchor.h\n", ""),
])
print("moved to view/")
