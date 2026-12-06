// scan135::Scanner as a Python class.
//
// Every device call releases the GIL. Callbacks into Python (load prompts, the
// line sink) take it again. The library's Scanner is not thread-safe: a lock
// that is only ever tried (never waited for) turns concurrent or re-entrant use
// into a RuntimeError instead of undefined behaviour or a deadlock.

#include "common.hpp"
#include "io.hpp"

#include "scan135/device/calibration.hpp"
#include "scan135/device/events.hpp"
#include "scan135/device/power_on.hpp"
#include "scan135/device/scan.hpp"
#include "scan135/genesys/scan_plan.hpp"
#include "scan135/image/tiff_writer.hpp"
#include "scan135/scanner.hpp"
#include "scan135/usb/open_scanner.hpp"

#include <nanobind/stl/filesystem.h>
#include <nanobind/stl/optional.h>
#include <nanobind/stl/pair.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>

namespace scan135py {

namespace {

using scan135::Scanner;
using scan135::device::CalibrationResult;
using scan135::device::LineSink;
using scan135::device::ScanReport;
using scan135::genesys::ScanRequest;

/** Lines between two checks for Ctrl+C while no Python code runs. */
constexpr std::size_t kSignalCheckLines = 64;

/**
 * The `cancelled` check of the library's waits: ends them when a signal handler
 * raised (Ctrl+C), keeping the exception for rethrow().
 *
 * The library asks it at least every 250 ms, without the GIL.
 */
class InterruptCheck {
public:
    [[nodiscard]] auto callback() -> std::function<bool()>
    {
        return [this] {
            nb::gil_scoped_acquire gil;
            if (PyErr_CheckSignals() == 0) {
                return false;
            }
            error_.emplace(); // takes the raised exception, e.g. KeyboardInterrupt
            return true;
        };
    }

    /** Raises the exception that cancelled the wait, if any. Needs the GIL. */
    void rethrow()
    {
        if (error_) {
            nb::python_error error = std::move(*error_);
            error_.reset();
            throw error;
        }
    }

private:
    std::optional<nb::python_error> error_;
};

class PyScanner {
public:
    explicit PyScanner(const std::filesystem::path& model_file) : scanner_(scan135::usb::open_scanner(model_file)) {}

    /** Runs @p f on the scanner with the GIL released. Needs the GIL when called. */
    template <typename F>
    auto use(F&& f)
    {
        std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
        if (!lock.owns_lock()) {
            throw std::runtime_error("the scanner is busy: it is used by another call or thread");
        }
        if (!scanner_) {
            throw nb::value_error("operation on a closed scanner");
        }
        nb::gil_scoped_release release;
        return std::forward<F>(f)(*scanner_);
    }

    void close()
    {
        std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
        if (!lock.owns_lock()) {
            throw std::runtime_error("the scanner is busy: it is used by another call or thread");
        }
        nb::gil_scoped_release release;
        scanner_.reset();
    }

    [[nodiscard]] auto closed() const -> bool { return !scanner_.has_value(); }

private:
    std::optional<Scanner> scanner_;
    std::mutex mutex_;
};

/** Scans with a new calibration, or with @p calibration if given. Needs the GIL. */
auto run_scan(PyScanner& scanner, const ScanRequest& request, const CalibrationResult* calibration,
              const LineSink& sink) -> ScanReport
{
    return scanner.use([&](Scanner& s) {
        return calibration == nullptr ? s.scan(request, sink) : s.scan(request, *calibration, sink);
    });
}

auto scan_to_array(PyScanner& scanner, const ScanRequest& request, const CalibrationResult* calibration)
    -> std::pair<ImageArray, ScanReport>
{
    const auto plan = Scanner::plan(request); // invalid requests fail before anything is allocated
    ImageBuffer image(request.lines, plan.geometry.output_pixels, scan135::device::scan_channels(plan));
    std::size_t index = 0;
    const LineSink sink = [&image, &index](const std::vector<std::uint16_t>& line) {
        image.set_line(index++, line);
        if (index % kSignalCheckLines == 0) {
            check_signals();
        }
    };
    ScanReport report = run_scan(scanner, request, calibration, sink);
    return {image.release(), std::move(report)};
}

auto scan_to_tiff(PyScanner& scanner, const ScanRequest& request, const std::filesystem::path& path,
                  const CalibrationResult* calibration, scan135::image::TiffCompression compression,
                  int deflate_level, bool big_tiff) -> ScanReport
{
    const auto plan = Scanner::plan(request);
    scan135::image::TiffFormat format;
    format.width = checked_u32(plan.geometry.output_pixels, "width");
    format.height = checked_u32(request.lines, "lines");
    format.channels = static_cast<std::uint16_t>(scan135::device::scan_channels(plan));
    format.dpi = request.dpi;
    format.compression = compression;
    format.deflate_level = deflate_level;
    format.big_tiff = big_tiff;

    OutputFile file(path);
    try {
        scan135::image::TiffWriter tiff(file.stream(), format);
        std::size_t lines = 0;
        const LineSink sink = [&tiff, &lines](const std::vector<std::uint16_t>& line) {
            tiff.write_line(line);
            if (++lines % kSignalCheckLines == 0) {
                check_signals();
            }
        };
        ScanReport report = run_scan(scanner, request, calibration, sink);
        tiff.finish();
        file.close();
        return report;
    }
    catch (...) {
        file.discard(); // without its directory the file is unreadable anyway
        throw;
    }
}

} // namespace

void bind_scanner(nb::module_& m)
{
    using scan135::HolderPosition;
    using scan135::LoadPrompt;
    using scan135::image::TiffCompression;

    nb::class_<PyScanner>(
        m, "Scanner",
        "One OpticFilm 135i, opened over USB.\n\n"
        "Loads the model file ``Scanapi_07b3_1436.ini`` (from the Windows driver package), then opens\n"
        "the first scanner found. Use it as a context manager, or call :meth:`close`.\n\n"
        "Every call blocks until the device has finished and releases the GIL meanwhile. A scanner\n"
        "serves one call at a time: a second call while one is running (from another thread, or from\n"
        "a callback) raises :class:`RuntimeError`.\n\n"
        "Raises:\n"
        "    ConfigError: the model file is missing or malformed (before any USB access).\n"
        "    UsbError: no scanner, no access to it, or claimed by another process.")
        .def(
            "__init__",
            [](PyScanner* self, const std::filesystem::path& model_file) {
                nb::gil_scoped_release release;
                new (self) PyScanner(model_file);
            },
            nb::arg("model_file"))
        .def("close", &PyScanner::close, "Closes the USB connection. Further calls raise ValueError.")
        .def_prop_ro("closed", &PyScanner::closed, "Whether :meth:`close` was called.")
        .def(
            "__enter__", [](PyScanner& self) -> PyScanner& { return self; }, nb::rv_policy::reference)
        .def(
            "__exit__", [](PyScanner& self, const nb::args& /*exc_info*/) { self.close(); })
        .def("__repr__",
             [](const PyScanner& self) {
                 return self.closed() ? "<scan135.Scanner (closed)>" : "<scan135.Scanner (open)>";
             })

        // ---- power-on ---------------------------------------------------
        .def(
            "is_initialised", [](PyScanner& self) { return self.use([](Scanner& s) { return s.initialised(); }); },
            "Whether the power-on sequence ran since the scanner was switched on.")
        .def(
            "initialise",
            [](PyScanner& self, bool newer_driver_registers) {
                scan135::device::PowerOnOptions options;
                options.newer_driver_registers = newer_driver_registers;
                return self.use([&options](Scanner& s) { return s.initialise(options); });
            },
            nb::kw_only(), nb::arg("newer_driver_registers") = true,
            "Runs the power-on sequence unless the scanner is initialised already. No motor movement.\n\n"
            "Args:\n"
            "    newer_driver_registers: also write the registers only the newer Windows driver writes.\n\n"
            "Returns:\n"
            "    True if it ran, False if the scanner was initialised already.")

        // ---- film holder ------------------------------------------------
        .def(
            "holder_position",
            [](PyScanner& self) { return self.use([](Scanner& s) { return s.holder(); }); },
            "Where the film holder is, from the two holder sensors.")
        .def(
            "load_holder",
            [](PyScanner& self, nb::handle timeout, nb::handle prompt) {
                const auto wait = to_milliseconds(timeout);
                std::function<void(LoadPrompt)> callback;
                if (!prompt.is_none()) {
                    // A borrowed handle: the caller's argument keeps the callable alive.
                    callback = [prompt](LoadPrompt p) {
                        nb::gil_scoped_acquire gil;
                        prompt(p);
                    };
                }
                InterruptCheck interrupt;
                const bool loaded =
                    self.use([&](Scanner& s) { return s.load_holder(wait, callback, interrupt.callback()); });
                interrupt.rethrow();
                return loaded;
            },
            nb::arg("timeout") = 120.0, nb::arg("prompt").none() = nb::none(),
            nb::sig("def load_holder(self, timeout: float | datetime.timedelta = 120.0, "
                    "prompt: collections.abc.Callable[[LoadPrompt], None] | None = None) -> bool"),
            "Gets a holder in; moves the motor.\n\n"
            "Returns at once if a holder is inside already. Otherwise a holder resting in the slot has\n"
            "to be pulled out first, then the scanner waits for one to be pushed in and feeds it while\n"
            "it is being pushed (the rollers catch it only then).\n\n"
            "Args:\n"
            "    timeout: how long to wait for the user in total, in seconds or as a timedelta.\n"
            "    prompt: called with a :class:`LoadPrompt` when the user has to act.\n\n"
            "Returns:\n"
            "    True if a holder is inside, False if nothing happened within the timeout.\n\n"
            "Raises:\n"
            "    KeyboardInterrupt: Ctrl+C while waiting for the user (noticed within 250 ms); nothing\n"
            "        has moved then. A feed already started is not interrupted.\n"
            "    ProtocolError: the scanner is not initialised, or the feed failed.")
        .def(
            "eject_holder", [](PyScanner& self) { self.use([](Scanner& s) { s.eject_holder(); }); },
            "Pushes the holder out at the front; moves the motor.\n\n"
            "Raises:\n"
            "    ProtocolError: no holder inside, or the move failed.")

        // ---- calibration and scan ---------------------------------------
        .def(
            "calibrate",
            [](PyScanner& self, const ScanRequest& mode) {
                return self.use([&mode](Scanner& s) { return s.calibrate(mode); });
            },
            nb::arg("mode"),
            "Calibrates for a mode (lamp only; no holder needed, no motor movement).\n\n"
            "The result can be passed to the scan methods in the same mode to save about 5 s per scan.\n"
            "``mode.lines`` is not used.")
        .def(
            "scan",
            [](PyScanner& self, const ScanRequest& request, nb::handle sink, const CalibrationResult* calibration) {
                const std::size_t channels = scan135::device::scan_channels(Scanner::plan(request));
                const LineSink line_sink = [sink, channels](const std::vector<std::uint16_t>& line) {
                    nb::gil_scoped_acquire gil;
                    sink(to_line_array(Samples(line), channels));
                };
                return run_scan(self, request, calibration, line_sink);
            },
            nb::arg("request"), nb::arg("sink"), nb::kw_only(), nb::arg("calibration").none() = nb::none(),
            nb::sig("def scan(self, request: ScanRequest, "
                    "sink: collections.abc.Callable[[numpy.typing.NDArray[numpy.uint16]], object], *, "
                    "calibration: Calibration | None = None) -> ScanReport"),
            "Calibrates (unless ``calibration`` is given) and scans, line by line.\n\n"
            "Needs a holder inside; it is home again when the call returns.\n\n"
            "Args:\n"
            "    request: what to scan.\n"
            "    sink: called with every output line, a ``(width, channels)`` uint16 array (R, G, B\n"
            "        and IR with ``request.infrared``). It runs inside the USB read loop: keep it short.\n"
            "        An exception raised by it ends the scan and propagates at once, without waiting\n"
            "        for the holder; the scanner drives it home by itself within seconds. Wait until\n"
            "        :meth:`holder_position` is ``INSIDE`` before the next scan.\n"
            "    calibration: an earlier calibration of the same mode, instead of a new one.\n\n"
            "Raises:\n"
            "    ValueError: an unsupported request, or a calibration of another mode.\n"
            "    ProtocolError: device errors and timeouts.")
        .def("scan_to_array", &scan_to_array, nb::arg("request"), nb::kw_only(),
             nb::arg("calibration").none() = nb::none(),
             "Scans into one ``(lines, width, channels)`` uint16 array.\n\n"
             "The array is allocated before the scan starts: a whole holder at 7200 dpi takes about\n"
             "4.5 GB. No Python code runs during the scan; Ctrl+C ends it.\n\n"
             "Returns:\n"
             "    The image and the scan report.")
        .def("scan_to_tiff", &scan_to_tiff, nb::arg("request"), nb::arg("path"), nb::kw_only(),
             nb::arg("calibration").none() = nb::none(), nb::arg("compression") = TiffCompression::Deflate,
             nb::arg("deflate_level") = 1, nb::arg("big_tiff") = false,
             "Scans straight into a 16-bit TIFF file (RGB, or RGBI with ``request.infrared``).\n\n"
             "Lines are written as they arrive, without Python code in between; Ctrl+C ends the scan.\n"
             "If the scan fails, the incomplete file is removed.")

        // ---- events -----------------------------------------------------
        .def(
            "wait_for_event",
            [](PyScanner& self, nb::handle timeout) {
                const auto wait = to_milliseconds(timeout);
                InterruptCheck interrupt;
                auto event = self.use([&](Scanner& s) { return s.wait_for_event(wait, interrupt.callback()); });
                interrupt.rethrow();
                return event;
            },
            nb::arg("timeout"),
            nb::sig("def wait_for_event(self, timeout: float | datetime.timedelta) -> DeviceEvent | None"),
            "Waits for the next button press or holder insertion.\n\n"
            "Returns:\n"
            "    The event, or None after the timeout.\n\n"
            "Raises:\n"
            "    KeyboardInterrupt: Ctrl+C while waiting (noticed within 250 ms).");
}

} // namespace scan135py
