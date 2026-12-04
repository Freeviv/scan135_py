# Suggestions for the scan135 C++ library

Found while writing these bindings against scan135 `0.1.0-beta.1` (commit `ca2041e`). The
bindings use only the public headers. Nothing below blocks them. Each item says what the
bindings do today instead.

## Build and packaging

1. **Push the release tag.** `docs/library.md` tells users to fetch `v0.1.0-beta.1`, but the
   remote has no tags. *Today:* the bindings pin the commit hash.

2. **Make the libraries position-independent regardless of hardening.** PIC is set inside
   `scan135_enable_hardening()`. With `SCAN135_ENABLE_HARDENING=OFF`, the static libraries
   cannot be linked into a shared object (a Python extension, a plugin). The same applies
   to an installed copy built that way. Set `POSITION_INDEPENDENT_CODE ON` in
   `scan135_configure_target()` unconditionally, or offer `BUILD_SHARED_LIBS`.
   *Today:* the bindings set `CMAKE_POSITION_INDEPENDENT_CODE ON` before fetching.

3. **Give the install rules a component, or skip them as a subproject.** With
   `FetchContent_MakeAvailable`, scan135's `install()` rules become part of the parent
   project. A parent that installs (every Python wheel build does) then ships scan135's
   headers, static libraries and CMake files too. Options: `COMPONENT scan135_development` on
   those rules, or an `SCAN135_INSTALL` option that defaults to `PROJECT_IS_TOP_LEVEL`.
   *Today:* the bindings install only the component `python`.

## API

4. **Accept line data without `std::vector`.** `LineSink`, `TiffWriter::write_line`,
   `DustRemover::push`, `FrameFinder::push` and `FrameSplitter::push` take
   `const std::vector<std::uint16_t>&`. Data from numpy (or any other buffer) must be copied
   into a vector first, once per line and stage. An overload taking
   `(const Sample* data, std::size_t size)` (C++17 has no `std::span`) would remove that copy.
   *Today:* one extra copy per line.

5. **A way to cancel a waiting call.** `load_holder()` waits up to its timeout (120 s in the
   example), and `wait_for_event()` likewise. Neither can be interrupted, e.g. by Ctrl+C
   from Python. A `std::function<bool()> cancelled` checked between the 250 ms event
   slices, or a shared stop flag, would allow it. `scan()` can already be ended by
   throwing from the sink. Document that this is supported and what state it leaves.
   *Today:* scans check for Ctrl+C every 64 lines; the waits run to their timeout.

6. **Equality for the value types.** `ChannelDelays` and `AfeWrite` have `operator==`.
   `ScanRequest`, `Frame`, `DeviceEvent` and `DustOptions` don't. *Today:* the bindings
   compare the fields themselves.

7. **Publish the supported resolutions and the line limit.** There is only
   `is_supported_dpi()`. The list {600, …, 7200} and the 10-inch holder area
   (`plan_scan()`'s line limit) are not public. A `kSupportedDpi` array and a
   `max_lines(dpi)` function (or `kHolderAreaInches`) would let callers offer choices
   without copying constants. *Today:* `SUPPORTED_DPI` and `HOLDER_INCHES` are duplicated
   in the bindings.

8. **A shared-ownership transport (optional).** `Scanner` takes
   `std::unique_ptr<usb::Transport>`. A transport implemented in Python (a simulator, a
   replay of a USB capture) cannot be passed cleanly, because the Python object must stay
   alive and owned by Python. An overload taking `std::shared_ptr<usb::Transport>` would let
   the bindings expose `Transport` for subclassing. *Today:* not bound.

9. **Consistent event names.** `to_string(Event)` returns "holder inserted" but
   "Positive button", "Negative button", … Pick one capitalisation. *Today:* passed through
   as is (`str(event)`).

10. **Save a calibration (optional).** `CalibrationResult` cannot be serialised. Saving it
    would allow reuse across processes, within the drift limits the docs describe.
    Deliberately leaving this out is fine. *Today:* not picklable.
