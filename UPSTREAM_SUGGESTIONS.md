# Suggestions for the scan135 C++ library

Collected while writing these bindings. Each item says what the bindings do today.

## Done in 0.1.0-beta.2

The first round, written against `0.1.0-beta.1`, was taken up in `0.1.0-beta.2`
(commit `5cae12b`), and the bindings use it:

| Suggestion | In the bindings |
|---|---|
| Release tags on the remote | pinned to the commit of `v0.1.0-beta.2` |
| Position-independent code without hardening | own `CMAKE_POSITION_INDEPENDENT_CODE` dropped |
| No install rules as a subproject (`SCAN135_INSTALL`) | the wheel holds only the component `python` |
| `(pointer, size)` overloads for line input | `TiffWriter`, `DustRemover`, `FrameFinder`, `FrameSplitter` read numpy arrays in place |
| `cancelled` callback for the waits | Ctrl+C ends `load_holder()` and `wait_for_event()` |
| A throwing sink aborts a scan (documented) | docstrings and README say what state it leaves |
| `operator==` for the value types | `__eq__` of `ScanRequest`, `Frame`, `DeviceEvent`, `DustOptions` |
| `kSupportedDpi`, `kHolderAreaInches`, `max_scan_lines()` | `SUPPORTED_DPI`, `HOLDER_INCHES`, `max_scan_lines()` |
| `Scanner` takes a `std::shared_ptr<usb::Transport>` | not used yet, see below |
| Lower-case event names | `str(event)`, e.g. "positive button" |

## Open

1. **Save a calibration (optional).** `CalibrationResult` cannot be serialised. Saving it
   would allow reuse across processes, within the drift limits the docs describe.
   Deliberately leaving this out is fine. *Today:* not picklable.

## Possible on the bindings side

- **A transport implemented in Python.** With the shared-ownership constructor, the bindings
  could expose `usb::Transport` for subclassing (a simulator, a replay of a USB capture) and
  hold the Python object alive through the `shared_ptr`. *Today:* not bound; planned
  (README, "Planned").
