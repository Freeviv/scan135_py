"""Exceptions of scan135.

The C++ library's exceptions are translated to these classes. Misuse such as an
unsupported scan request raises the built-in :class:`ValueError` instead.
"""

from __future__ import annotations

__all__ = ["ConfigError", "Error", "FileFormatError", "ProtocolError", "UsbError"]


class Error(RuntimeError):
    """Base class of errors reported by the device, the model file or an input file."""


class ProtocolError(Error):
    """The scanner answered unexpectedly.

    A short transfer, a missing acknowledge, a timeout, or a wrong device state
    ("not initialised", "no film holder inside", ...). After one in a holder move
    or scan the holder may be anywhere: check :meth:`Scanner.holder_position`.
    """


class UsbError(Error):
    """A USB operation failed: device missing, not accessible, or busy.

    Attributes:
        code: The backend's error code (a ``libusb_error`` value).
    """

    def __init__(self, message: str, code: int = 0) -> None:
        super().__init__(message)
        self.code = code

    def __reduce__(self) -> tuple[type[UsbError], tuple[str, int]]:
        return type(self), (str(self), self.code)


class ConfigError(Error):
    """The model file is missing, malformed, or lacks a scan mode.

    Attributes:
        line: The 1-based line of the offending input, 0 if not applicable.
    """

    def __init__(self, message: str, line: int = 0) -> None:
        super().__init__(message)
        self.line = line

    def __reduce__(self) -> tuple[type[ConfigError], tuple[str, int]]:
        return type(self), (str(self), self.line)


class FileFormatError(Error):
    """An input file (a TIFF to post-process) is malformed or of an unsupported kind."""
