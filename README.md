# scan135 for Python

Python bindings for [scan135](https://github.com/Freeviv/scan135), the native driver
library for the Plustek OpticFilm 135i film scanner (USB `07b3:1436`). Scan, remove dust
and split frames from Python scripts, with numpy arrays as image data.

```python
import scan135

request = scan135.ScanRequest.whole_holder(1200)  # 10 inches at 1200 dpi
with scan135.Scanner("Scanapi_07b3_1436.ini") as scanner:
    scanner.initialise()  # power-on, if not done yet
    if scanner.load_holder(timeout=120, prompt=print):  # waits for the user
        scanner.scan_to_tiff(request, "holder.tif")
        scanner.eject_holder()

for frame, path in scan135.split_frames("holder.tif", "frame"):
    print(frame, "->", path)  # frame_1.tif, frame_2.tif, ...
```

Status: follows scan135 **0.1.0-beta.2**. Both the C++ API and these bindings may still
change. The bindings use only the library's public headers.

## Standards followed

| Concern | Standard / tool |
|---|---|
| Build interface | PEP 517/518 (`pyproject.toml`), backend [scikit-build-core](https://scikit-build-core.readthedocs.io/) (CMake), as the [Scientific Python development guide](https://learn.scientific-python.org/development/guides/packaging-compiled/) recommends for compiled C++ |
| Metadata | PEP 621 `[project]`, PEP 639 license expression, PEP 735 dependency groups |
| Bindings | [nanobind](https://nanobind.readthedocs.io/), with a stable-ABI (PEP 384, `abi3`) wheel for CPython ≥ 3.12 |
| Typing | PEP 561 (`py.typed`), stubs generated at build time by `nanobind.stubgen` (PEP 484) |
| Image data | numpy arrays (zero-copy hand-off from C++), any C-contiguous `uint16` buffer accepted as input |
| Style | PEP 8 names, PEP 257 docstrings (Google style), `ruff`, `mypy --strict` |
| Tests | `pytest`, hardware tests opt-in |

## Installing

Build dependencies (Debian/Ubuntu):

```sh
sudo apt install build-essential cmake ninja-build pkg-config libusb-1.0-0-dev zlib1g-dev python3-dev
pip install .
```

The build fetches the C++ library from GitHub at the pinned commit (`SCAN135_PY_GIT_TAG` in
`CMakeLists.txt`). Alternatives:

```sh
pip install . -Ccmake.define.FETCHCONTENT_SOURCE_DIR_SCAN135=/path/to/scan135   # local checkout
pip install . -Ccmake.define.SCAN135_PY_SYSTEM_LIBRARY=ON                       # find_package(scan135)
```

The extension links libusb dynamically. For wheels that run on other machines, run them
through `auditwheel repair`, as the release workflow does.

**Prebuilt wheels** are attached to each [GitHub release](https://github.com/Freeviv/scan135_py/releases):
Linux x86_64 and aarch64, glibc (manylinux_2_28) and musl (musllinux_1_2), for CPython
3.10, 3.11 and one abi3 wheel for 3.12 and later. Install one with `pip install <wheel file>`.
The wheels bundle libusb (LGPL-2.1-or-later) as a replaceable shared library; its exact
source is attached to the same release. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)
for all bundled components, their licenses and how to use your own libusb.

**Device access** and the **model file** work as for the C++ library. Install
`packaging/udev/60-scan135.rules` from scan135 to `/etc/udev/rules.d/`. You also need
`Scanapi_07b3_1436.ini` from the Windows driver package. It is not distributed here.

## Using it

Everything is in the `scan135` package. Each class and function has docstrings and type stubs.

### Image data

Lines are `numpy.uint16` arrays shaped `(width, channels)`. Whole images are
`(lines, width, channels)`. Channels are R, G, B, plus IR for `infrared=True` scans.
`scan135.plan(request)` gives the shape before scanning. `SUPPORTED_DPI` lists the
resolutions, `max_scan_lines(dpi)` the most lines (the whole holder). Values are linear
sensor values after shading. Negatives are not inverted. Open light clips at 65535 on purpose.

### Scanning

| Method | Gets the lines |
|---|---|
| `scanner.scan(request, sink)` | `sink(line)` per line, inside the USB read loop: keep it short |
| `scanner.scan_to_array(request)` | `(image, report)`, one array allocated up front (7200 dpi whole holder ≈ 4.5 GB) |
| `scanner.scan_to_tiff(request, path)` | written to a 16-bit TIFF as they arrive, no Python in between |

Every scan method calibrates first. Pass `calibration=scanner.calibrate(request)`, or
`report.calibration` from an earlier scan, to reuse a calibration in the same mode. This
saves about 5 s per scan.

### Post-processing

| | |
|---|---|
| `read_tiff(path)`, `write_tiff(path, image, dpi=...)` | whole files as arrays |
| `TiffReader`, `TiffWriter` | line by line; `TiffReader` is iterable, both are context managers |
| `remove_dust(src, dst)` / `DustRemover` | IR dust and scratch removal (colour film only) |
| `find_frames(src)` / `FrameFinder` | holder type and frame positions; `image[frame.slices]` cuts one out |
| `split_frames(src, prefix)` / `FrameSplitter` | one TIFF per frame |
| `read_holder_code(lines, dpi)` | holder type from the code holes |

The streaming classes (`DustRemover`, `FrameSplitter`) return the finished lines from
`push()` and `finish()`. They don't call back into Python.

### Threads, the GIL and Ctrl+C

- Every device call and all heavy image work releases the GIL, so other Python threads keep
  running. A full 7200 dpi scan takes about 9.5 minutes. Put it on a worker thread if your
  program has a UI.
- One `Scanner` serves one call at a time. A second call while one runs raises
  `RuntimeError` instead of corrupting the device state. This covers calls from another
  thread and calls from a `sink` or `prompt` callback.
- Ctrl+C (or any exception raised in `sink`) ends a scan. The library ends the scan,
  switches the lamp off and raises at once. The scanner then drives the holder home by
  itself within a few seconds: wait until `holder_position()` is `INSIDE` before the next
  scan or `eject_holder()`.
- Ctrl+C also ends `load_holder()` and `wait_for_event()` while they wait (within 250 ms)
  and raises `KeyboardInterrupt`. Nothing has moved then; a feed already started finishes.

### Errors

| Exception | When |
|---|---|
| `scan135.UsbError` (`.code`) | USB transfer failed, scanner missing, no access, or busy |
| `scan135.ProtocolError` | unexpected device answer, timeout, wrong state ("not initialised", "no film holder inside") |
| `scan135.ConfigError` (`.line`) | malformed model file or a mode missing from it |
| `scan135.FileFormatError` | a TIFF the reader does not support |
| `ValueError` | invalid request or argument, checked before the device is touched |
| `OSError` subclasses | files that cannot be opened or written |

All four `scan135` exceptions derive from `scan135.Error`, a `RuntimeError`.

### Not bound

`Scanner.protocol()`, `transport()`, `model()`, `MotionTiming` and the `genesys::`,
`config::` and `device::` free functions are for driver development, not scripting. They are
left out. A transport implemented in Python is planned (see below).

### Planned

- **USB transport in Python.** Expose `scan135.usb.Transport` for subclassing, so a
  `Scanner` can run on a transport written in Python: a simulator for tests without
  hardware, or a replay of a recorded USB capture. Since 0.1.0-beta.2 the library takes
  the transport as a `std::shared_ptr`, so the bindings can keep the Python object alive
  for as long as the scanner uses it. Open questions: the GIL around each transfer (one
  call per USB transfer, so per-call overhead matters during scans), and how exceptions
  raised in Python map to the library's `UsbError`.

## Development

```sh
python -m venv .venv && . .venv/bin/activate
pip install scikit-build-core nanobind --group dev       # pip >= 25.1 for --group
pip install --no-build-isolation -e .                    # rebuilds on import after C++ changes
pytest
SCAN135_MODEL_FILE=/path/to/Scanapi_07b3_1436.ini pytest -m hardware   # read-only device checks
```

Layout:

| Path | Content |
|---|---|
| `src/_core/` | the nanobind extension `scan135._core` (C++) |
| `src/scan135/` | the Python package: re-exports, exceptions, file helpers |
| `tests/` | pytest suite (no scanner needed, except `test_hardware.py`) |
| `examples/scan_holder.py` | scan a holder, remove dust, split frames |

### Making a release

1. Set `version` in `pyproject.toml` (PEP 440, e.g. `0.1.0b2`) and merge it into `main`.
2. Publish a GitHub release whose tag is that version, e.g. `v0.1.0b2` or `v0.1.0-beta.2`.

The workflow `.github/workflows/release.yml` then checks that the tag matches the version,
builds the sdist and the wheels with [cibuildwheel](https://cibuildwheel.pypa.io/) (settings
in `[tool.cibuildwheel]`), runs the test suite against every wheel, checks that each bundles
only libusb and carries the license files, and attaches all files plus the libusb source
tarball to the release, usually within 15 minutes. To update libusb, change
`tools/libusb.env` (version, URL, checksum of a signature-verified tarball) and the version
in `THIRD_PARTY_NOTICES.md`. Pull requests that touch the build run the same
build without uploading. Locally: `pipx run cibuildwheel --platform linux` (needs Docker).

## License

MIT, see [LICENSE](LICENSE). Not affiliated with or endorsed by Plustek Inc.
