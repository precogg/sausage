#!/usr/bin/env python3
"""Make packages/runner/font/overlay.font, the font of the panels in `sausage dev`, and put its license beside it.

    blood build packages/cli -o build/sausage && python3 tools/make_dev_font.py

It is OpenMono (https://github.com/anomalyco/openmono), semi-condensed and medium, under the SIL Open Font License 1.1. Only
the atlas is kept here, so nobody needs the font to build. Run this again to change the characters below.
"""

import hashlib
import subprocess
import tempfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "packages/runner/font"
# A commit, not a tag: a tag can be moved.
PIN = "6a91729ee0fcdd22894bac658db77145cf128401"
URL = f"https://raw.githubusercontent.com/anomalyco/openmono/{PIN}"
FONT = ("fonts/OpenMono/ttf/OpenMono-SemiCondensedMedium.ttf", "2ee57ae8ffd2fcef216222e812d9d9f36e5a8a46efdd6e66fe6e248ee99cfc16")
LICENSE = ("OFL.txt", "1cd7104eb5b154ededc31554380a42d73aff422da1be1e726e3317581b6b4962")
# Beside ASCII: punctuation, arrows, marks, box drawing, and blocks for small charts.
EXTRA = "°±·×–—‘’“”•…←↑→↓↳▲▶▼◀◆■□○●│─┌┐└┘├┤┬┴┼░▒▓█▁▂▃▄▅▆▇µ"


def fetch(what: tuple[str, str]) -> bytes:
    path, want = what
    with urllib.request.urlopen(f"{URL}/{path}") as r:
        data = r.read()
    got = hashlib.sha256(data).hexdigest()
    if got != want:
        raise SystemExit(f"{path} is not the pinned file: sha256 {got}, not {want}")
    return data


def main() -> None:
    with tempfile.TemporaryDirectory() as t:
        game = Path(t)
        (game / "assets").mkdir()
        (game / "assets/mono.ttf").write_bytes(fetch(FONT))
        (game / "assets/overlay.font.toml").write_text(f'font = "mono.ttf"\npx_per_em = 32\ncharset = "ascii"\nextra_chars = "{EXTRA}"\n')
        (game / "sausage.toml").write_text(f'[project]\nname = "overlay"\n[engine]\npath = "{ROOT.as_posix()}"\n')
        subprocess.run([ROOT / "build/sausage", "cook"], cwd=game, check=True)
        made = [p for p in (game / ".sausage/assets").iterdir() if p.read_bytes()[:4] == b"SAT1"]
        assert len(made) == 1, made
        OUT.mkdir(exist_ok=True)
        (OUT / "overlay.font").write_bytes(made[0].read_bytes())
    (OUT / "OFL.txt").write_bytes(fetch(LICENSE))
    print(f"made {OUT / 'overlay.font'} ({(OUT / 'overlay.font').stat().st_size} bytes)")


if __name__ == "__main__":
    main()
