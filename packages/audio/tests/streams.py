"""Run from any directory after tools/build_deps.py. Optional --sanitize address or thread."""
import argparse
import base64
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sanitize", choices=["address", "thread"])
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    tone = (root / "src/tone_tests.blood").read_text().split('"""')[1]
    with tempfile.TemporaryDirectory() as tmp:
        exe = str(Path(tmp) / "streams")
        opts = ["-fno-omit-frame-pointer", "-fsanitize=" + args.sanitize] if args.sanitize else []
        subprocess.run([
            os.environ.get("CC", "clang"), "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror",
            *opts, "-Ivendor/include", "-Icsrc", "tests/streams.c", "csrc/mixer.c", "csrc/decode.c",
            "-Lvendor/lib", "-lSDL3", "-lm", "-ldl", "-lpthread", "-o", exe,
        ], cwd=root, check=True)
        subprocess.run([exe], input=base64.b64decode(tone), check=True,
                       env={**os.environ, "SDL_AUDIO_DRIVER": "dummy"})


if __name__ == "__main__":
    main()
