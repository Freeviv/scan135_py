"""Scan a whole film holder into a TIFF, then cut out its frames.

The Python counterpart of the C++ library's examples/scan_holder.cpp:

    python examples/scan_holder.py Scanapi_07b3_1436.ini scans/holder.tif --dpi 1200

The holder passes out at the back of the scanner during the scan: keep about
25 cm free behind it.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

import scan135

MESSAGES = {
    scan135.LoadPrompt.REMOVE_HOLDER: "A holder rests in the slot: pull it out first.",
    scan135.LoadPrompt.INSERT_HOLDER: "Push the holder into the slot until the scanner takes it.",
}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("model_file", type=Path, help="Scanapi_07b3_1436.ini")
    parser.add_argument("output", type=Path, help="TIFF file to write")
    parser.add_argument("--dpi", type=int, default=600, choices=scan135.SUPPORTED_DPI)
    parser.add_argument("--negative", action="store_true", help="negative film")
    parser.add_argument("--ir", action="store_true", help="add an infrared channel and remove dust")
    parser.add_argument("--split", action="store_true", help="also write one TIFF per frame")
    args = parser.parse_args()

    film = scan135.FilmMode.NEGATIVE if args.negative else scan135.FilmMode.POSITIVE
    request = scan135.ScanRequest.whole_holder(args.dpi, film=film, infrared=args.ir)
    plan = scan135.plan(request)  # checks the request before the scanner is touched
    print(f"{plan.width} x {request.lines} pixels, {plan.channels} channels")

    with scan135.Scanner(args.model_file) as scanner:
        if scanner.initialise():
            print("scanner initialised")
        if not scanner.load_holder(timeout=120, prompt=lambda p: print(MESSAGES[p])):
            print("no holder inserted", file=sys.stderr)
            return 1
        # After a failed scan the holder may be anywhere (see scan135.ProtocolError),
        # so it is only ejected after a successful one.
        report = scanner.scan_to_tiff(request, args.output)
        print(f"wrote {report.output_lines} lines to {args.output}")
        scanner.eject_holder()

    scan = args.output
    if args.ir:
        clean = args.output.with_name(f"{args.output.stem}_clean.tif")
        stats = scan135.remove_dust(args.output, clean)
        print(f"dust removal: {stats.defect_fraction:.2%} of the film corrected -> {clean}")
        scan = clean
    if args.split:
        prefix = scan.with_suffix("")
        for frame, path in scan135.split_frames(scan, prefix):
            print(f"  {frame.width} x {frame.height} at ({frame.x}, {frame.y}) -> {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
