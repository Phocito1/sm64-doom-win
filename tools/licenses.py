"""Collects the licences of everything inside n64.dll and the two programs -> build/licenses. play/build.py runs it.   python tools/licenses.py"""
import pathlib
import shutil

import config

ROOT = pathlib.Path(__file__).resolve().parent.parent
ARES, OUT = ROOT / "external/ares", ROOT / "build/licenses"


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    rdp, share = ARES / "ares/n64/vulkan/parallel-rdp", config.get("ucrt64").parent / "share/licenses"
    for name, source in (("ares", ROOT / "emulator/LICENSE-ares.txt"), ("parallel-rdp", rdp / "LICENSE"), ("sljit", ARES / "thirdparty/sljit/LICENSE"), ("gcc", share / "gcc/COPYING.RUNTIME"), ("winpthreads", share / "winpthreads/COPYING")):
        shutil.copyfile(source, OUT / f"{name}.txt")
    text = (rdp / "volk/volk.h").read_text()
    (OUT / "volk.txt").write_text(text[text.rindex("/**"):])


if __name__ == "__main__":
    main()
