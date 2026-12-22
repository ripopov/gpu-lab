"""Verify the bundled LTE subframe and optionally stage it for the HIP app."""

import argparse
import hashlib
import struct
import zipfile
from io import BytesIO
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SIZES = {"grid": 537600, "fronthaul.bin": 275760, "grid.rgb": 201600}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, help="staging directory")
    args = parser.parse_args()
    files = {}
    for line in (ROOT / "fixtures/SHA256SUMS").read_text().splitlines():
        digest, name = line.split("  ", 1)
        data = (ROOT / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            parser.error(f"checksum mismatch for {name}")
        files[name] = data

    raw = files["fixtures/input.macdump"]
    # The LTED cell body starts at byte 14. TTI radio time is at byte 34.
    if len(raw) != 4685 or struct.unpack_from("<HHI", raw, 14) != (42, 4, 1):
        parser.error("expected a single four-port TTI for PCI 42")
    if struct.unpack_from("<H", raw, 34)[0] != 2:
        parser.error("expected frame 0, subframe 2")
    with zipfile.ZipFile(BytesIO(files["fixtures/reference.zip"])) as archive:
        if sorted(archive.namelist()) != sorted(SIZES):
            parser.error("unexpected reference archive contents")
        refs = {name: archive.read(name) for name in SIZES}
        for name, size in SIZES.items():
            if len(refs[name]) != size:
                parser.error(f"wrong size for {name}")
    print("Verified one TTI, frame 0, subframe 2, four ports, 64-QAM")

    if args.out is not None:
        args.out.mkdir(parents=True, exist_ok=True)
        (args.out / "input.macdump").write_bytes(raw)
        ref = args.out / "reference"
        ref.mkdir(exist_ok=True)
        for name, data in refs.items():
            (ref / name).write_bytes(data)
        print(f"Staged input and references in {args.out}")


if __name__ == "__main__":
    main()
