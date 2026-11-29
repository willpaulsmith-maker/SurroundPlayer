#!/usr/bin/env python3
# Adds a Windows build (and the PDF manual) to the `releases` branch checkout and rewrites its
# README's download table, newest first. Used by .github/workflows/windows.yml on commits to main
# whose message contains [publish].
#   publish_releases.py <releases checkout> <exe> <manual pdf> <app title> <repo url> <main sha>
import hashlib, os, re, shutil, sys

rel, exe, pdf, title, repo, sha = sys.argv[1:7]
os.makedirs(os.path.join(rel, "Windows"), exist_ok=True)
shutil.copy2(exe, os.path.join(rel, "Windows", os.path.basename(exe)))
if os.path.exists(pdf):
    shutil.copy2(pdf, os.path.join(rel, os.path.basename(pdf)))

def ver(name):
    m = re.search(r"(\d+)\.(\d+)\.(\d+)", name)
    return tuple(map(int, m.groups())) if m else (0, 0, 0)

def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()

def table(folder):
    d = os.path.join(rel, folder)
    if not os.path.isdir(d):
        return ""
    files = sorted((f for f in os.listdir(d) if not f.startswith(".")), key=ver, reverse=True)
    rows = ["| File | Version | Size | SHA-256 |", "|---|---|---|---|"]
    for i, f in enumerate(files):
        p = os.path.join(d, f)
        v = ".".join(map(str, ver(f)))
        mb = os.path.getsize(p) / 1e6
        name = f"**[{folder}/{f}]({folder}/{f})** (latest)" if i == 0 else f"[{folder}/{f}]({folder}/{f})"
        rows.append(f"| {name} | {v} | {mb:.0f} MB | `{sha256(p)}` |")
    return "\n".join(rows) + "\n"

manual = os.path.basename(pdf)
text = f"""# {title} releases

Downloads only; the source is on [`main`]({repo}/tree/main). Newest first.
The [user manual (PDF)]({manual}) covers installing and using it
(also on main: [{manual}]({repo}/blob/main/docs/{manual})).

## Windows

{table("Windows")}
Windows 10/11, 64-bit, nothing else to install. It isn't code-signed yet: if SmartScreen warns,
**More info** → **Run anyway**. Latest Windows build from main {sha[:7]}.
See the [README]({repo}/blob/main/README.md) and the [changelog]({repo}/blob/main/CHANGELOG.md).
"""
mac = table("macOS")
if mac:
    text += f"""
## macOS

{mac}
Not signed by a registered developer yet: the first time, right-click it in Finder → **Open** → **Open**.
macOS builds are made on a Mac (see the README), so they can lag behind Windows.
"""
with open(os.path.join(rel, "README.md"), "w", encoding="utf-8", newline="\n") as f:
    f.write(text)
print(text.encode("ascii", "replace").decode())
