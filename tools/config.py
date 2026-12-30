"""Where things are on this PC: config.json in the main folder (example: config.example.json). Paths may be relative to the main folder."""
import json
import pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
FILE = ROOT / "config.json"
NEEDS = {
    "ucrt64": "the folder ucrt64/bin of MSYS2 with clang", "rom": "an unmodified Super Mario 64 (US) as .z64 file (only for release.py, which looks that nothing of it gets into the download)",
    "game": "the unpacked download of sm64-doom-n64-emuonly4controller, with the folders episodes and program (only for release.py)", "trailer": "the trailer, from tools/trailer.py of sm64-doom-n64-emuonly4controller (only for release.py)",
}


def get(name):
    if not FILE.exists():
        raise SystemExit("config.json is missing. Copy config.example.json to config.json and write your own paths into it.")
    v = json.loads(FILE.read_text(encoding="utf-8")).get(name)
    if not v:
        raise SystemExit(f'config.json has no "{name}": {NEEDS[name]}')
    return (ROOT / v).resolve()
