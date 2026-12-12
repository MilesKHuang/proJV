"""Step 1 of the layout: external lives inside the harness now; the CI cache keys follow."""
import io
import glob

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

for wf in glob.glob(r"D:\ws\proJV\.github\workflows\*.yml"):
    edit(wf, [("'external/**'", "'projv_harness/external/**'"),
              ("(external/curl-8.21.0)", "(projv_harness/external/curl-8.21.0)")])
