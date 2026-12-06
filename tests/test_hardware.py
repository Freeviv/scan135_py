"""Read-only checks against a connected scanner.

Run with ``SCAN135_MODEL_FILE=/path/to/Scanapi_07b3_1436.ini pytest -m hardware``.
Nothing here moves the motor or switches the lamp on.
"""

from __future__ import annotations

from pathlib import Path

import pytest

import scan135

pytestmark = pytest.mark.hardware


def test_open_and_query(model_file: Path) -> None:
    with scan135.Scanner(model_file) as scanner:
        assert not scanner.closed
        assert isinstance(scanner.is_initialised(), bool)
        assert isinstance(scanner.holder_position(), scan135.HolderPosition)
        event = scanner.wait_for_event(0.05)
        assert event is None or isinstance(event, scan135.DeviceEvent)
    assert scanner.closed
    with pytest.raises(ValueError, match="closed"):
        scanner.holder_position()


def test_timeouts_are_validated(model_file: Path) -> None:
    with scan135.Scanner(model_file) as scanner:
        with pytest.raises(ValueError, match="not negative"):
            scanner.wait_for_event(-1)
        with pytest.raises(TypeError):
            scanner.wait_for_event("soon")  # type: ignore[arg-type]


def test_second_open_fails(model_file: Path) -> None:
    with scan135.Scanner(model_file), pytest.raises(scan135.UsbError):
        scan135.Scanner(model_file)
