"""Drive the Plustek OpticFilm 135i film scanner from Python.

Bindings of the scan135 C++ library (https://github.com/Freeviv/scan135)::

    import scan135

    request = scan135.ScanRequest.whole_holder(1200)
    with scan135.Scanner("Scanapi_07b3_1436.ini") as scanner:
        scanner.initialise()
        if scanner.load_holder(timeout=120, prompt=print):
            scanner.scan_to_tiff(request, "holder.tif")
            scanner.eject_holder()

Image data are numpy ``uint16`` arrays shaped ``(lines, width, channels)``, with
the channels R, G, B and, for infrared scans, IR. Values are linear sensor
values; negatives are not inverted.
"""

from __future__ import annotations

from importlib.metadata import PackageNotFoundError
from importlib.metadata import version as _distribution_version

from ._core import (
    HOLDER_INCHES,
    LIBRARY_VERSION,
    LIBRARY_VERSION_INFO,
    PRODUCT_ID,
    SUPPORTED_DPI,
    VENDOR_ID,
    Calibration,
    DeviceEvent,
    DustOptions,
    DustRemover,
    DustStats,
    Event,
    FilmMode,
    Frame,
    FrameFinder,
    FrameLayout,
    FrameSplitter,
    HolderCode,
    HolderPosition,
    HolderType,
    LevelStats,
    LoadPrompt,
    Scanner,
    ScanGeometry,
    ScanPlan,
    ScanReport,
    ScanRequest,
    TiffCompression,
    TiffInfo,
    TiffReader,
    TiffWriter,
    decode_event,
    is_supported_dpi,
    max_scan_lines,
    plan,
    read_holder_code,
)
from ._errors import ConfigError, Error, FileFormatError, ProtocolError, UsbError
from ._helpers import find_frames, read_tiff, remove_dust, split_frames, write_tiff

try:
    __version__ = _distribution_version("scan135")
except PackageNotFoundError:  # not installed, e.g. imported from a build tree
    __version__ = "0+unknown"

__all__ = [
    "HOLDER_INCHES",
    "LIBRARY_VERSION",
    "LIBRARY_VERSION_INFO",
    "PRODUCT_ID",
    "SUPPORTED_DPI",
    "VENDOR_ID",
    "Calibration",
    "ConfigError",
    "DeviceEvent",
    "DustOptions",
    "DustRemover",
    "DustStats",
    "Error",
    "Event",
    "FileFormatError",
    "FilmMode",
    "Frame",
    "FrameFinder",
    "FrameLayout",
    "FrameSplitter",
    "HolderCode",
    "HolderPosition",
    "HolderType",
    "LevelStats",
    "LoadPrompt",
    "ProtocolError",
    "ScanGeometry",
    "ScanPlan",
    "ScanReport",
    "ScanRequest",
    "Scanner",
    "TiffCompression",
    "TiffInfo",
    "TiffReader",
    "TiffWriter",
    "UsbError",
    "__version__",
    "decode_event",
    "find_frames",
    "is_supported_dpi",
    "max_scan_lines",
    "plan",
    "read_holder_code",
    "read_tiff",
    "remove_dust",
    "split_frames",
    "write_tiff",
]
