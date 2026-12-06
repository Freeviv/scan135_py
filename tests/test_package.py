from __future__ import annotations

import copy
import pickle

import pytest

import scan135
from scan135 import FilmMode, ScanRequest


def test_versions() -> None:
    assert scan135.LIBRARY_VERSION == "0.1.0-beta.2"
    assert scan135.LIBRARY_VERSION_INFO == (0, 1, 0)
    assert isinstance(scan135.__version__, str)


def test_usb_ids() -> None:
    assert scan135.VENDOR_ID == 0x07B3
    assert scan135.PRODUCT_ID == 0x1436


def test_public_names_exist() -> None:
    for name in scan135.__all__:
        assert hasattr(scan135, name), name


def test_supported_dpi() -> None:
    assert scan135.SUPPORTED_DPI == (600, 1200, 1800, 2400, 3600, 7200)
    assert all(scan135.is_supported_dpi(dpi) for dpi in scan135.SUPPORTED_DPI)
    assert not scan135.is_supported_dpi(300)


def test_max_scan_lines() -> None:
    assert scan135.HOLDER_INCHES == 10
    assert scan135.max_scan_lines(600) == 6000
    assert scan135.max_scan_lines(7200) == scan135.HOLDER_INCHES * 7200
    with pytest.raises(ValueError, match="resolution"):
        scan135.max_scan_lines(500)


# ---- ScanRequest ---------------------------------------------------------


def test_request_defaults_and_keywords() -> None:
    request = ScanRequest(1200, 100, film=FilmMode.NEGATIVE, infrared=True)
    assert (request.dpi, request.lines, request.film, request.infrared) == (
        1200,
        100,
        FilmMode.NEGATIVE,
        True,
    )
    default = ScanRequest()
    assert (default.dpi, default.film, default.infrared) == (600, FilmMode.POSITIVE, False)


def test_request_film_and_infrared_are_keyword_only() -> None:
    with pytest.raises(TypeError):
        ScanRequest(600, 100, FilmMode.NEGATIVE)  # type: ignore[misc]


def test_whole_holder() -> None:
    request = ScanRequest.whole_holder(2400, infrared=True)
    assert request.lines == scan135.HOLDER_INCHES * 2400
    assert request.infrared
    with pytest.raises(ValueError, match="resolution"):
        ScanRequest.whole_holder(500)


def test_request_value_semantics() -> None:
    a = ScanRequest(600, 10)
    assert a == ScanRequest(600, 10)
    assert a != ScanRequest(600, 11)
    assert a != "not a request"
    with pytest.raises(TypeError):
        hash(a)
    assert pickle.loads(pickle.dumps(a)) == a
    b = copy.copy(a)
    b.lines = 20
    assert a.lines == 10
    assert "dpi=600" in repr(a)
    assert "lines=10" in repr(a)


# ---- plan ----------------------------------------------------------------


@pytest.mark.parametrize(
    ("dpi", "width"), [(600, 864), (1200, 1728), (2400, 3456), (7200, 10368)]
)
def test_plan_width(dpi: int, width: int) -> None:
    plan = scan135.plan(ScanRequest(dpi, 10))
    assert plan.width == width
    assert plan.geometry.output_pixels == width
    assert plan.channels == 3
    assert plan.shape == (10, width, 3)


def test_plan_infrared_adds_a_channel() -> None:
    plan = scan135.plan(ScanRequest(600, 10, infrared=True))
    assert plan.channels == 4
    assert plan.exposures == 2
    assert plan.model_file_mode == "PositiveToggle/Color/600"


def test_plan_negative_window_is_wider() -> None:
    assert scan135.plan(ScanRequest(600, 10, film=FilmMode.NEGATIVE)).width == 876


def test_plan_2400_is_read_at_3600() -> None:
    plan = scan135.plan(ScanRequest(2400, 10))
    assert plan.model_file_mode == "Positive/Color/3600"
    assert plan.geometry.needs_horizontal_scaling


def test_plan_returns_a_copy_of_the_request() -> None:
    plan = scan135.plan(ScanRequest(600, 10))
    plan.request.lines = 99
    assert plan.request.lines == 10


@pytest.mark.parametrize(
    "request_",
    [ScanRequest(500, 10), ScanRequest(600, 0), ScanRequest(600, 6001)],
    ids=["dpi", "no-lines", "too-many-lines"],
)
def test_plan_rejects_invalid_requests(request_: ScanRequest) -> None:
    with pytest.raises(ValueError, match=r"resolution|lines"):
        scan135.plan(request_)


def test_plan_accepts_the_whole_holder() -> None:
    assert scan135.plan(ScanRequest(600, 6000)).shape == (6000, 864, 3)


# ---- events --------------------------------------------------------------


def test_decode_event() -> None:
    event = scan135.decode_event(0x08)
    assert event.kind is scan135.Event.HOLDER_INSERTED
    assert event.code == 0x08
    assert str(event) == "holder inserted"
    assert event == scan135.decode_event(0x08)
    assert hash(event) == hash(scan135.decode_event(0x08))
    assert scan135.decode_event(0x99).kind is scan135.Event.UNKNOWN


@pytest.mark.parametrize(
    ("code", "name"),
    [
        (0x20, "positive button"),
        (0x40, "negative button"),
        (0x04, "custom button"),
        (0x44, "eject button"),
    ],
)
def test_event_names_are_lower_case(code: int, name: str) -> None:
    assert str(scan135.decode_event(code)) == name


# ---- errors --------------------------------------------------------------


def test_error_hierarchy() -> None:
    for cls in (
        scan135.ProtocolError,
        scan135.UsbError,
        scan135.ConfigError,
        scan135.FileFormatError,
    ):
        assert issubclass(cls, scan135.Error)
    assert issubclass(scan135.Error, RuntimeError)


def test_errors_keep_their_attributes_when_pickled() -> None:
    usb = pickle.loads(pickle.dumps(scan135.UsbError("busy", -6)))
    assert (str(usb), usb.code) == ("busy", -6)
    config = pickle.loads(pickle.dumps(scan135.ConfigError("line 3: bad", 3)))
    assert (str(config), config.line) == ("line 3: bad", 3)


def test_missing_model_file_is_a_config_error(tmp_path) -> None:
    # The model file is loaded before any USB access, so this needs no scanner.
    with pytest.raises(scan135.ConfigError):
        scan135.Scanner(tmp_path / "missing.ini")


def test_malformed_model_file_is_a_config_error(tmp_path) -> None:
    model = tmp_path / "Scanapi_07b3_1436.ini"
    model.write_text("this is not a model file\n")
    with pytest.raises(scan135.ConfigError) as error:
        scan135.Scanner(model)
    assert error.value.line == 1
