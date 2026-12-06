from __future__ import annotations

import copy
from pathlib import Path

import numpy as np
import pytest

import scan135
from scan135 import DustOptions, DustRemover, Frame, FrameFinder, FrameSplitter, HolderType


def film_rgbi(height: int, width: int, *, specks: tuple[tuple[int, int], ...] = ()) -> np.ndarray:
    """A flat colour-film RGBI scan, with 2 x 2 pixel dust specks at the given (y, x)."""
    image = np.empty((height, width, 4), dtype=np.uint16)
    image[..., :3] = 30000
    image[..., 3] = 40000
    for y, x in specks:
        image[y : y + 2, x : x + 2, :3] = 5000
        image[y : y + 2, x : x + 2, 3] = 10000
    return image


# ---- dust removal ----------------------------------------------------------


def test_dust_options_scale_with_dpi() -> None:
    low, high = DustOptions.for_dpi(600), DustOptions.for_dpi(2400)
    assert (low.radius, low.search, low.grow) == (7, 14, 1)
    assert (high.radius, high.search, high.grow) == (28, 56, 2)
    assert DustOptions(radius=5).radius == 5
    assert "radius=7" in repr(low)


def test_dust_options_value_semantics() -> None:
    a = DustOptions.for_dpi(600)
    assert a == DustOptions.for_dpi(600)
    assert a != DustOptions.for_dpi(2400)
    assert a != "not options"
    with pytest.raises(TypeError):
        hash(a)
    b = copy.copy(a)
    b.radius = 3
    assert a.radius == 7


def run_remover(remover: DustRemover, image: np.ndarray) -> np.ndarray:
    out = []
    for line in image:
        out.extend(remover.push(line))
    out.extend(remover.finish())
    return np.stack(out)


def test_dust_speck_is_filled() -> None:
    image = film_rgbi(200, 200, specks=((100, 100),))
    remover = DustRemover(200, dpi=600)
    cleaned = run_remover(remover, image)
    assert cleaned.shape == (200, 200, 3)
    assert cleaned.dtype == np.uint16
    np.testing.assert_array_equal(cleaned[100:102, 100:102], 30000)
    stats = remover.stats
    assert stats.film == 200 * 200
    assert stats.defects == stats.filled == 16
    assert stats.defect_fraction == pytest.approx(16 / 40000)


def test_dust_remover_needs_options_or_dpi() -> None:
    with pytest.raises(ValueError, match="dpi"):
        DustRemover(10)


def test_dust_remover_checks_the_line_length() -> None:
    with pytest.raises(ValueError, match="samples"):
        DustRemover(10, dpi=600).push(np.zeros((10, 3), dtype=np.uint16))


def test_dust_remover_finish_twice() -> None:
    remover = DustRemover(10, dpi=600)
    remover.finish()
    with pytest.raises(RuntimeError):
        remover.finish()


def test_remove_dust_file(tmp_path: Path) -> None:
    scan135.write_tiff(tmp_path / "in.tif", film_rgbi(120, 90, specks=((50, 40),)), dpi=600)
    stats = scan135.remove_dust(tmp_path / "in.tif", tmp_path / "out.tif")
    assert stats.defects > 0
    cleaned = scan135.read_tiff(tmp_path / "out.tif")
    assert cleaned.shape == (120, 90, 3)
    np.testing.assert_array_equal(cleaned, 30000)


def test_remove_dust_refuses_a_picture_in_ir(tmp_path: Path) -> None:
    # Dark dots everywhere: the IR channel "shows the picture", as with silver film.
    image = film_rgbi(200, 200)
    image[(np.arange(200) % 6 < 2)[:, None] & (np.arange(200) % 6 < 2)[None, :]] = (
        5000,
        5000,
        5000,
        10000,
    )
    scan135.write_tiff(tmp_path / "in.tif", image, dpi=600)
    with pytest.raises(ValueError, match="defect"):
        scan135.remove_dust(tmp_path / "in.tif", tmp_path / "out.tif")
    assert not (tmp_path / "out.tif").exists()
    stats = scan135.remove_dust(tmp_path / "in.tif", tmp_path / "out.tif", max_defect_fraction=None)
    assert stats.defect_fraction > 0.4


def test_remove_dust_needs_ir(tmp_path: Path) -> None:
    scan135.write_tiff(tmp_path / "rgb.tif", np.zeros((4, 4, 3), dtype=np.uint16), dpi=600)
    with pytest.raises(ValueError, match="IR"):
        scan135.remove_dust(tmp_path / "rgb.tif", tmp_path / "out.tif")


def test_remove_dust_refuses_the_same_file(tmp_path: Path) -> None:
    scan135.write_tiff(tmp_path / "in.tif", film_rgbi(4, 4), dpi=600)
    with pytest.raises(ValueError, match="same file"):
        scan135.remove_dust(tmp_path / "in.tif", tmp_path / "in.tif")


# ---- frames ------------------------------------------------------------------


def test_frame_value_semantics() -> None:
    frame = Frame(1, 2, 3, 4)
    assert (frame.x, frame.y, frame.width, frame.height, frame.empty) == (1, 2, 3, 4, False)
    assert frame == Frame(1, 2, 3, 4)
    assert frame != Frame(1, 2, 3, 4, empty=True)
    assert len({frame, Frame(1, 2, 3, 4)}) == 1
    assert frame.slices == (slice(2, 6), slice(1, 4))
    assert repr(frame) == "Frame(x=1, y=2, width=3, height=4, empty=False)"


def test_frame_splitter_matches_numpy_slicing() -> None:
    image = np.arange(20 * 8 * 3, dtype=np.uint16).reshape(20, 8, 3)
    frames = [Frame(1, 2, 3, 4), Frame(0, 10, 8, 5)]
    splitter = FrameSplitter(8, 3, frames)
    parts: list[list[np.ndarray]] = [[], []]
    for line in image:
        for index, part in splitter.push(line):
            parts[index].append(part)
    assert splitter.lines == 20
    for frame, lines in zip(frames, parts, strict=True):
        np.testing.assert_array_equal(np.stack(lines), image[frame.slices])


def test_frame_splitter_rejects_overlap() -> None:
    with pytest.raises(ValueError, match="overlap"):
        FrameSplitter(8, 3, [Frame(0, 0, 2, 5), Frame(4, 3, 2, 5)])


def test_no_frames_in_a_blank_scan() -> None:
    finder = FrameFinder(864, 3, 600)
    finder.push_image(np.full((600, 864, 3), 50000, dtype=np.uint16))
    layout = finder.finish()
    assert layout.holder is HolderType.UNKNOWN
    assert layout.frames == []
    with pytest.raises(RuntimeError):
        finder.finish()


def test_find_frames_array_needs_dpi() -> None:
    with pytest.raises(TypeError, match="dpi"):
        scan135.find_frames(np.zeros((4, 4, 3), dtype=np.uint16))  # type: ignore[call-overload]


def test_split_frames_without_frames(tmp_path: Path) -> None:
    scan135.write_tiff(tmp_path / "blank.tif", np.full((600, 864, 3), 50000, np.uint16), dpi=600)
    assert scan135.split_frames(tmp_path / "blank.tif", tmp_path / "frame") == []
    assert list(tmp_path.glob("frame_*")) == []


def test_holder_code_of_a_blank_scan() -> None:
    code = scan135.read_holder_code(np.full((200, 864, 3), 50000, dtype=np.uint16), 600)
    assert not code.holder_found
    assert code.holder_type is HolderType.UNKNOWN
    assert len(code.holes) == 4


def test_holder_code_needs_three_dimensions() -> None:
    with pytest.raises(ValueError, match="lines, width, channels"):
        scan135.read_holder_code(np.zeros((10, 30), dtype=np.uint16), 600)
