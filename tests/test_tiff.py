from __future__ import annotations

from pathlib import Path

import numpy as np
import pytest

import scan135
from scan135 import TiffCompression, TiffReader, TiffWriter


@pytest.mark.parametrize("compression", [TiffCompression.DEFLATE, TiffCompression.NONE])
@pytest.mark.parametrize("channels", [1, 3, 4])
def test_round_trip(tmp_path: Path, rng: np.random.Generator, compression, channels: int) -> None:
    image = rng.integers(0, 65536, size=(37, 29, channels), dtype=np.uint16)
    path = tmp_path / "image.tif"
    with TiffWriter(path, 29, 37, channels, dpi=600, compression=compression) as writer:
        for line in image:
            writer.write_line(line)
        assert writer.lines_written == 37
    assert writer.closed

    with TiffReader(path) as reader:
        info = reader.info
        assert (info.width, info.height, info.channels, info.dpi) == (29, 37, channels, 600)
        assert info.shape == image.shape
        assert info.compression is compression
        assert not info.big_tiff
        np.testing.assert_array_equal(reader.read(), image)
        assert reader.lines_read == 37


def test_helpers_round_trip(tmp_path: Path, rng: np.random.Generator) -> None:
    image = rng.integers(0, 65536, size=(10, 8, 3), dtype=np.uint16)
    scan135.write_tiff(tmp_path / "a.tif", image, dpi=1200)
    np.testing.assert_array_equal(scan135.read_tiff(tmp_path / "a.tif"), image)


def test_greyscale_2d(tmp_path: Path, rng: np.random.Generator) -> None:
    image = rng.integers(0, 65536, size=(5, 6), dtype=np.uint16)
    scan135.write_tiff(tmp_path / "grey.tif", image)
    np.testing.assert_array_equal(scan135.read_tiff(tmp_path / "grey.tif"), image[:, :, None])


def test_write_tiff_needs_uint16(tmp_path: Path) -> None:
    with pytest.raises(TypeError, match="uint16"):
        scan135.write_tiff(tmp_path / "f.tif", np.zeros((2, 2, 3), dtype=np.float32))


def test_iteration_yields_lines(tmp_path: Path, rng: np.random.Generator) -> None:
    image = rng.integers(0, 65536, size=(4, 3, 3), dtype=np.uint16)
    scan135.write_tiff(tmp_path / "a.tif", image)
    with TiffReader(tmp_path / "a.tif") as reader:
        lines = list(reader)
        assert reader.read_line() is None
    assert len(lines) == 4
    assert all(line.shape == (3, 3) and line.dtype == np.uint16 for line in lines)
    np.testing.assert_array_equal(np.stack(lines), image)


def test_wrong_line_length(tmp_path: Path) -> None:
    with TiffWriter(tmp_path / "a.tif", 4, 1) as writer:
        with pytest.raises(ValueError, match="samples"):
            writer.write_line(np.zeros(5, dtype=np.uint16))
        writer.write_line(np.zeros((4, 3), dtype=np.uint16))


def test_finish_needs_every_line(tmp_path: Path) -> None:
    writer = TiffWriter(tmp_path / "a.tif", 4, 2)
    writer.write_line(np.zeros((4, 3), dtype=np.uint16))
    with pytest.raises(RuntimeError):
        writer.finish()
    writer.abort()
    assert writer.closed
    assert not (tmp_path / "a.tif").exists()


def test_exception_in_context_removes_the_file(tmp_path: Path) -> None:
    path = tmp_path / "a.tif"
    with pytest.raises(KeyError), TiffWriter(path, 4, 2):
        raise KeyError("stop")
    assert not path.exists()


def test_closed_writer_rejects_lines(tmp_path: Path) -> None:
    writer = TiffWriter(tmp_path / "a.tif", 1, 1, 1)
    writer.write_line(np.zeros(1, dtype=np.uint16))
    writer.finish()
    with pytest.raises(ValueError, match="closed"):
        writer.write_line(np.zeros(1, dtype=np.uint16))


def test_invalid_format(tmp_path: Path) -> None:
    with pytest.raises(ValueError, match="unsupported channel count 2"):
        TiffWriter(tmp_path / "a.tif", 4, 4, channels=2)
    assert not (tmp_path / "a.tif").exists()


def test_missing_file(tmp_path: Path) -> None:
    with pytest.raises(FileNotFoundError):
        TiffReader(tmp_path / "missing.tif")


def test_not_a_tiff(tmp_path: Path) -> None:
    path = tmp_path / "text.tif"
    path.write_text("hello")
    with pytest.raises(scan135.FileFormatError):
        TiffReader(path)


def test_unwritable_directory(tmp_path: Path) -> None:
    with pytest.raises(FileNotFoundError):
        TiffWriter(tmp_path / "no" / "such" / "dir.tif", 1, 1)
