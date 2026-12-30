"""Puts the Windows download together in build/release: a folder and a zip, the trailer, checksums and a virus scan with Windows Defender.
Run emulator/build.sh and play/build.py before. The game itself comes finished from the download of sm64-doom-n64-emuonly4controller (config.json, "game"): the input files, the program that starts the cartridge, and Freedoom's licence and credits.

    python tools/release.py [--version 1.1] [--no-scan]
"""
import argparse
import hashlib
import pathlib
import shutil
import subprocess
import zipfile

import config

ROOT = pathlib.Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
OUT = BUILD / "release"


def put(source, target):
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, target)


def fill(folder):
    game = config.get("game")
    put(game / "program/boot.bin", folder / "program/boot.bin")
    for e in "1234":
        put(game / f"episodes/episode-{e}.n64replay", folder / f"episodes/episode-{e}.n64replay")
    for f in (game / "licenses/Freedoom").iterdir():
        put(f, folder / "licenses/Freedoom" / f.name)
    for f in (BUILD / "licenses").glob("*.txt"):
        put(f, folder / "licenses" / f.name)
    for n in ("Coin Operated.exe", "n64.dll"):
        put(BUILD / n, folder / n)
    put(ROOT / "LICENSE", folder / "LICENSE.txt"), put(ROOT / "CREDITS.md", folder / "licenses/CREDITS.md"), put(ROOT / "docs/README.txt", folder / "README.txt")


def check(folder):
    """nothing of the cartridge or of this PC may be inside"""
    rom = config.get("rom").read_bytes()
    home = [str(pathlib.Path.home()).lower(), pathlib.Path.home().name.lower(), *(str(config.get(n).parent).lower().replace("\\", s) for n in ("rom", "game") for s in "\\/")]
    # 48 bytes that also stand in the cartridge, at places that are a multiple of 16 there. Repeated values and tables that only count up do not count
    pieces = (rom[i:i + 48] for i in range(0, len(rom) - 48, 16))
    known = {p for p in pieces if len(set(p)) > 12 and len({b - a & 255 for a, b in zip(p, p[1:])}) > 4}
    bad = []
    for f in sorted(folder.rglob("*")):
        if not f.is_file():
            continue
        d, name = f.read_bytes(), f.relative_to(folder).as_posix()
        if f.suffix.lower() in (".z64", ".wad", ".state", ".rom", ".m64") or f.suffix == ".n64replay" and f.parent.name != "episodes":
            bad.append(f"{name}: this kind of file must not be in")
        hits = [i for i in range(0, max(0, len(d) - 48)) if d[i:i + 48] in known]
        if hits:
            bad.append(f"{name}: {len(hits)} places like in the cartridge, first at {hits[0]:#x}")
        low = d.lower()
        for h in home:
            for v in (h.encode(), h.encode("utf-16le")):
                if v in low:
                    bad.append(f"{name}: has the text {h!r} of this PC")
    return bad


def pack(folder):
    file = folder.with_suffix(".zip") if "." not in folder.name else folder.parent / (folder.name + ".zip")
    with zipfile.ZipFile(file, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for f in sorted(folder.rglob("*")):
            if f.is_file():
                i = zipfile.ZipInfo(f"{folder.name}/{f.relative_to(folder).as_posix()}", (2026, 12, 30, 12, 0, 0))
                i.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(i, f.read_bytes())
    return file


def scan(path):
    exe = pathlib.Path(r"C:\Program Files\Windows Defender\MpCmdRun.exe")
    r = subprocess.run([str(exe), "-Scan", "-ScanType", "3", "-File", str(path), "-DisableRemediation"], capture_output=True, text=True)
    v = subprocess.run(["powershell", "-NoProfile", "-Command", "$s = Get-MpComputerStatus; $s.AMProductVersion + ' ' + $s.AntivirusSignatureVersion"], capture_output=True, text=True).stdout.strip()
    return r.returncode, f"Microsoft Defender, program and signatures {v}: " + " ".join(r.stdout.split())


def main():
    a = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    a.add_argument("--version", default="1.1"), a.add_argument("--no-scan", action="store_true")
    a = a.parse_args()
    shutil.rmtree(OUT, ignore_errors=True)
    OUT.mkdir(parents=True)
    folder = OUT / f"Coin-Operated-{a.version}-windows"
    folder.mkdir()
    fill(folder)
    bad = check(folder)
    if bad:
        raise SystemExit("NOT GOOD FOR A RELEASE:\n" + "\n".join(bad))
    print("nothing of the cartridge or of this PC is inside")
    trailer = OUT / "Coin-Operated-trailer.mp4"
    put(config.get("trailer"), trailer)
    files = [pack(folder), folder / "Coin Operated.exe", folder / "n64.dll", trailer]
    lines = [f"{hashlib.sha256(f.read_bytes()).hexdigest()}  {f.relative_to(OUT).as_posix()}" for f in files]
    print(files[0].name, files[0].stat().st_size, "bytes")
    (OUT / "SHA256SUMS.txt").write_text("\n".join(lines) + "\n", newline="\n")
    print("\n".join(lines))
    if not a.no_scan:
        code, text = scan(OUT)
        print("scan:", code, text)
        (OUT / "virus-scan.txt").write_text(text.replace(str(OUT), "the release folder") + "\n")
        if code:
            raise SystemExit("the virus scan did not come out clean")


if __name__ == "__main__":
    main()
