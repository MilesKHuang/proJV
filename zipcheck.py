"""What the 0.9.0 Windows archive actually holds: the two binaries, the SDK half, and the data."""
import os
import zipfile

zip_path = r"D:\ws\proJV\build\dist\proJV-0.9.0-windows-x64.zip"
expected = ["proJV_tui.exe", "proJV_studio.exe", "sdk/include/projv/sdk.h",
            "sdk/lib/proJV_lib.lib", "sdk/lib/cmake/projv/projv-config.cmake", "sdk/README.md",
            "README.md", "README_zh.md", "LICENSE"]

with zipfile.ZipFile(zip_path) as z:
    names = z.namelist()
    root = names[0].split("/")[0] + "/"
    rel = [n[len(root):] for n in names if n != root]
    print("archive: %s (%.1f MB, %d entries)" % (os.path.basename(zip_path),
                                                 os.path.getsize(zip_path) / 1e6, len(names)))
    print("\ntop level:")
    for n in sorted(x for x in rel if x and x.count("/") == 0):
        print("   ", n)
    print("\nrequired files:")
    for want in expected:
        size = z.getinfo(root + want).file_size if root + want in names else None
        print("   %-44s %s" % (want, "%d bytes" % size if size is not None else "MISSING"))
    data = [x for x in rel if x.startswith("projv_files/")]
    print("\nprojv_files: %d entries" % len(data))
    for kind in ("theme/", "squads/", "pytool/"):
        print("   %-10s %d" % (kind, len([x for x in data if kind in x])))
    for absent in ("config.toml", "prompts/", "sessions/", "logs/", "mcp.json"):
        hit = any(x.startswith("projv_files/" + absent) for x in data)
        print("   %-14s in archive: %s" % (absent, hit))
