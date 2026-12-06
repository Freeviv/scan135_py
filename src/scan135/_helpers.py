"""File-level conveniences built on the streaming classes of the extension module."""

from __future__ import annotations

import os
from contextlib import ExitStack
from pathlib import Path
from typing import TYPE_CHECKING, overload

import numpy as np

from ._core import (
    DustOptions,
    DustRemover,
    DustStats,
    Frame,
    FrameFinder,
    FrameLayout,
    FrameSplitter,
    TiffCompression,
    TiffReader,
    TiffWriter,
)

if TYPE_CHECKING:
    from numpy.typing import NDArray

    StrPath = str | os.PathLike[str]

__all__ = ["find_frames", "read_tiff", "remove_dust", "split_frames", "write_tiff"]

#: More defect pixels than this share of the film means the IR channel shows the
#: picture, not dust (silver black-and-white film, Kodachrome); as ``scan135ctl dust``.
DEFAULT_MAX_DEFECT_FRACTION = 0.02


def read_tiff(path: StrPath) -> NDArray[np.uint16]:
    """Reads a 16-bit TIFF as scan135 writes it.

    Returns:
        A ``(height, width, channels)`` array.

    Raises:
        FileFormatError: another kind of file or TIFF layout.
    """
    with TiffReader(path) as reader:
        return reader.read()


def write_tiff(
    path: StrPath,
    image: NDArray[np.uint16],
    *,
    dpi: int = 0,
    compression: TiffCompression = TiffCompression.DEFLATE,
    deflate_level: int = 1,
    big_tiff: bool = False,
) -> None:
    """Writes a 16-bit TIFF.

    Args:
        path: the file to write.
        image: ``(height, width)`` greyscale or ``(height, width, channels)`` with 1, 3 (RGB)
            or 4 (RGB plus IR) channels, dtype ``uint16``.
        dpi: resolution tags; 0 leaves them out.
        compression: strip compression.
        deflate_level: zlib level 1 (fastest) to 9.
        big_tiff: force BigTIFF; chosen automatically when the file could pass 4 GiB.
    """
    if image.dtype != np.uint16:
        raise TypeError(f"expected a uint16 image, got {image.dtype}")
    if image.ndim == 2:
        image = image[:, :, np.newaxis]
    if image.ndim != 3:
        raise ValueError(f"expected a (height, width[, channels]) image, got shape {image.shape}")
    height, width, channels = image.shape
    with TiffWriter(
        path,
        width,
        height,
        channels,
        dpi=dpi,
        compression=compression,
        deflate_level=deflate_level,
        big_tiff=big_tiff,
    ) as writer:
        writer.write(np.ascontiguousarray(image))


def remove_dust(
    source: StrPath,
    destination: StrPath,
    *,
    options: DustOptions | None = None,
    max_defect_fraction: float | None = DEFAULT_MAX_DEFECT_FRACTION,
) -> DustStats:
    """Removes dust and scratches from an RGBI TIFF (a scan with ``infrared=True``).

    Streams the file: memory use stays at a few hundred lines even at 7200 dpi.

    Args:
        source: an RGBI TIFF.
        destination: the cleaned RGB TIFF to write.
        options: parameters; default ``DustOptions.for_dpi()`` of the file's resolution.
        max_defect_fraction: if more of the film than this counts as defect, the IR channel
            shows the picture itself (silver black-and-white film, Kodachrome): nothing is
            written and ValueError is raised. None writes the result anyway.

    Returns:
        What the filter did.

    Raises:
        ValueError: no IR channel, no resolution and no options, the same file twice, or
            too many defects.
    """
    if os.path.exists(destination) and os.path.samefile(source, destination):
        raise ValueError("source and destination are the same file")
    with TiffReader(source) as reader:
        info = reader.info
        if info.channels != 4:
            raise ValueError(f"{os.fspath(source)} has no IR channel (scan with infrared=True)")
        if options is None:
            if info.dpi == 0:
                raise ValueError(f"{os.fspath(source)} has no resolution: pass options")
            options = DustOptions.for_dpi(info.dpi)
        remover = DustRemover(info.width, options=options)
        with TiffWriter(destination, info.width, info.height, 3, dpi=info.dpi) as writer:
            for line in reader:
                for cleaned in remover.push(line):
                    writer.write_line(cleaned)
            for cleaned in remover.finish():
                writer.write_line(cleaned)
            stats = remover.stats
            if max_defect_fraction is not None and stats.defect_fraction > max_defect_fraction:
                # Raised inside the writer's context: the output file is removed.
                raise ValueError(
                    f"{stats.defect_fraction:.1%} of the film counts as defect: the IR channel"
                    " follows the picture (silver black-and-white film or Kodachrome?);"
                    " nothing written"
                )
    return stats


@overload
def find_frames(
    source: StrPath, *, dpi: int | None = None, inset_mm: float = 0.2
) -> FrameLayout: ...
@overload
def find_frames(source: NDArray[np.uint16], *, dpi: int, inset_mm: float = 0.2) -> FrameLayout: ...
def find_frames(
    source: StrPath | NDArray[np.uint16], *, dpi: int | None = None, inset_mm: float = 0.2
) -> FrameLayout:
    """Finds the holder type and frames of a whole-holder scan.

    Args:
        source: a TIFF file, or a ``(lines, width, channels)`` array.
        dpi: the scan resolution; read from a file if not given.
        inset_mm: each frame is shrunk by this much on every side.

    Returns:
        The holder type and the windows, top to bottom; ``frame.empty`` marks a window
        without film.
    """
    if isinstance(source, np.ndarray):
        if dpi is None:
            raise TypeError("find_frames() of an array needs dpi")
        if source.dtype != np.uint16:
            raise TypeError(f"expected a uint16 image, got {source.dtype}")
        if source.ndim != 3:
            raise ValueError(f"expected a (lines, width, channels) array, got shape {source.shape}")
        finder = FrameFinder(source.shape[1], source.shape[2], dpi, inset_mm=inset_mm)
        finder.push_image(np.ascontiguousarray(source))
        return finder.finish()
    with TiffReader(source) as reader:
        info = reader.info
        dpi = dpi or info.dpi
        if not dpi:
            raise ValueError(f"{os.fspath(source)} has no resolution: pass dpi")
        finder = FrameFinder(info.width, info.channels, dpi, inset_mm=inset_mm)
        for line in reader:
            finder.push(line)
    return finder.finish()


def split_frames(
    source: StrPath,
    prefix: StrPath,
    *,
    include_empty: bool = False,
    inset_mm: float = 0.2,
) -> list[tuple[Frame, Path]]:
    """Cuts the frames of a whole-holder TIFF scan into one TIFF each.

    Frames are numbered by their window, top to bottom, from 1: ``<prefix>_1.tif``,
    ``<prefix>_2.tif``, ... (as ``scan135ctl split``). Two passes over the file; memory
    use stays small at any resolution.

    Args:
        source: the scan, with a resolution tag.
        prefix: path prefix of the frame files.
        include_empty: also write windows without film.
        inset_mm: each frame is shrunk by this much on every side.

    Returns:
        The frames written and their files.
    """
    layout = find_frames(source, inset_mm=inset_mm)
    selected = [
        (frame, Path(f"{os.fspath(prefix)}_{number}.tif"))
        for number, frame in enumerate(layout.frames, start=1)
        if include_empty or not frame.empty
    ]
    if not selected:
        return []
    frames = [frame for frame, _ in selected]
    with TiffReader(source) as reader, ExitStack() as outputs:
        info = reader.info
        writers = [
            outputs.enter_context(
                TiffWriter(path, frame.width, frame.height, info.channels, dpi=info.dpi)
            )
            for frame, path in selected
        ]
        splitter = FrameSplitter(info.width, info.channels, frames)
        for line in reader:
            for index, part in splitter.push(line):
                writers[index].write_line(part)
    return selected
