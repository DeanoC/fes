"""Build the original PC Engine HuCard video, audio and input diagnostic."""
import argparse
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


def build(output: Path) -> None:
    source = Path(__file__).resolve().parents[1] / "diagnostics/mister-pce"
    with TemporaryDirectory() as temporary:
        obj = Path(temporary) / "hucard.o"
        subprocess.run(["ca65", str(source / "hucard.s"), "-o", str(obj)], check=True)
        subprocess.run(["ld65", "-C", str(source / "hucard.cfg"), "-o", str(output), str(obj)], check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    build(parser.parse_args().output)
