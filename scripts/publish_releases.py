#!/usr/bin/env python3
# Adds a build (the Windows exe, or the Mac zip/pkg) and the PDF manual to the `releases` branch
# checkout and rewrites its README's download tables, newest first. Used by .github/workflows/
# windows.yml and macos.yml on commits to main whose message contains [publish].
#   publish_releases.py <releases checkout> <file> <manual pdf or ""> <app title> <repo url> <main sha> [folder]
# folder: Windows (default) or macOS.
import hashlib, os, re, shutil, sys

rel, exe, pdf, title, repo, sha = sys.argv[1:7]
folder = sys.argv[7] if len(sys.argv) > 7 else "Windows"
os.makedirs(os.path.join(rel, folder), exist_ok=True)
shutil.copy2(exe, os.path.join(rel, folder, os.path.basename(exe)))
if pdf and os.path.exists(pdf):
    shutil.copy2(pdf, os.path.join(rel, os.path.basename(pdf)))
else:   # keep linking the manual already on the branch
    have = [f for f in os.listdir(rel) if f.lower().endswith(".pdf") and "manual" in f.lower()]
    pdf = have[0] if have else "manual.pdf"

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
    # newest first; for the same version the installer (Setup) before the portable exe
    files = sorted((f for f in os.listdir(d) if not f.startswith(".")),
                   key=lambda f: (ver(f), "setup" in f.lower()), reverse=True)
    rows = ["| File | Version | Size | SHA-256 |", "|---|---|---|---|"]
    for i, f in enumerate(files):
        p = os.path.join(d, f)
        v = ".".join(map(str, ver(f)))
        mb = os.path.getsize(p) / 1e6
        latest = ver(f) == ver(files[0])
        name = f"**[{folder}/{f}]({folder}/{f})** (latest)" if latest else f"[{folder}/{f}]({folder}/{f})"
        rows.append(f"| {name} | {v} | {mb:.0f} MB | `{sha256(p)}` |")
    return "\n".join(rows) + "\n"

manual = os.path.basename(pdf)
text = f"""# {title} releases

Downloads only; the source is on [`main`]({repo}/tree/main). Newest first.
The [user manual (PDF)]({manual}) covers installing and using it
(also on main: [{manual}]({repo}/blob/main/docs/{manual})).

## Windows

{table("Windows")}
Windows 10/11, 64-bit. **`…-Setup-…exe`** installs it (Start menu, desktop shortcut, *Open with* for
music and video files, an uninstaller in Settings ▸ Apps; no administrator rights needed). The plain
`…-windows-x64.exe` runs as it is, without installing. Neither is code-signed yet: if SmartScreen
warns, **More info** → **Run anyway**.
See the [README]({repo}/blob/main/README.md) and the [changelog]({repo}/blob/main/CHANGELOG.md).
"""
mac = table("macOS")
if mac:
    text += f"""
## macOS

{mac}
macOS 14 or later, Apple Silicon and Intel. Not signed by a registered developer yet: the first time,
right-click it in Finder → **Open** → **Open**.
"""
with open(os.path.join(rel, "README.md"), "w", encoding="utf-8", newline="\n") as f:
    f.write(text)
print(text.encode("ascii", "replace").decode())
print("latest", folder, "build from main", sha[:7])
