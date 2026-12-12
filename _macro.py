"""The example squads macro points at the moved directory."""
import io

path = r"D:\ws\proJV\CMakeLists.txt"
raw = io.open(path, "rb").read()
text = raw.decode("utf-8", "surrogateescape")
old = "PROJV_EXAMPLE_SQUADS_DIR=\"${CMAKE_SOURCE_DIR}/projv_files/squads\""
new = "PROJV_EXAMPLE_SQUADS_DIR=\"${CMAKE_SOURCE_DIR}/assets/projv_files/squads\""
assert old in text, "macro line not found"
io.open(path, "wb").write(text.replace(old, new).encode("utf-8", "surrogateescape"))
print("macro updated")
