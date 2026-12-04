// Value types of the device API: scan requests and plans, calibration, reports, events.

#include "common.hpp"

#include "scan135/device/calibration.hpp"
#include "scan135/device/events.hpp"
#include "scan135/device/scan.hpp"
#include "scan135/device_ids.hpp"
#include "scan135/genesys/scan_geometry.hpp"
#include "scan135/genesys/scan_plan.hpp"
#include "scan135/scanner.hpp"
#include "scan135/version.hpp"

#include <nanobind/stl/string.h>
#include <nanobind/stl/string_view.h>
#include <nanobind/stl/tuple.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <tuple>

namespace scan135py {

namespace {

using scan135::genesys::FilmMode;
using scan135::genesys::ScanGeometry;
using scan135::genesys::ScanPlan;
using scan135::genesys::ScanRequest;

/** Resolutions the library accepts, in ascending order. */
constexpr unsigned kSupportedDpi[] = {600, 1200, 1800, 2400, 3600, 7200};
/** ScanRequest::lines is limited to this many inches of the holder (AreaPage). */
constexpr unsigned kHolderInches = 10;

auto request_repr(const ScanRequest& r) -> nb::str
{
    return nb::str("ScanRequest(dpi={!r}, lines={!r}, film={!r}, infrared={!r})")
        .format(r.dpi, r.lines, r.film, r.infrared);
}

auto stats_repr(const scan135::device::LevelStats& s) -> nb::str
{
    return nb::str("LevelStats(mean={!r}, deviation={!r})").format(to_tuple(s.mean), to_tuple(s.deviation));
}

} // namespace

void bind_types(nb::module_& m)
{
    namespace device = scan135::device;

    // ---- constants -------------------------------------------------------
    m.attr("LIBRARY_VERSION") = scan135::kVersion;
    m.attr("LIBRARY_VERSION_INFO") =
        nb::make_tuple(scan135::kVersionMajor, scan135::kVersionMinor, scan135::kVersionPatch);
    m.attr("VENDOR_ID") = scan135::kPlustekVendorId;
    m.attr("PRODUCT_ID") = scan135::kOpticFilm135iProductId;
    {
        nb::list dpis;
        for (const unsigned dpi : kSupportedDpi) {
            dpis.append(dpi);
        }
        m.attr("SUPPORTED_DPI") = nb::tuple(dpis);
    }
    m.attr("HOLDER_INCHES") = kHolderInches;

    // ---- enums -----------------------------------------------------------
    nb::enum_<FilmMode>(m, "FilmMode", "Film type: selects the model file section and, for negatives, a wider window.")
        .value("POSITIVE", FilmMode::Positive, "Slides and positive film.")
        .value("NEGATIVE", FilmMode::Negative, "Negative film, delivered as scanned (not inverted).");

    nb::enum_<scan135::HolderPosition>(m, "HolderPosition", "Where a film holder is, from the two holder sensors.")
        .value("NONE", scan135::HolderPosition::None, "The slot is empty.")
        .value("AT_ENTRANCE", scan135::HolderPosition::AtEntrance,
               "In the slot, not fed (pushed in, resting, or ejected and not pulled out).")
        .value("INSIDE", scan135::HolderPosition::Inside, "Fed in, ready to scan.");

    nb::enum_<scan135::LoadPrompt>(m, "LoadPrompt", "What Scanner.load_holder() needs the user to do.")
        .value("REMOVE_HOLDER", scan135::LoadPrompt::RemoveHolder,
               "A holder rests in the slot: it cannot be fed, pull it out first.")
        .value("INSERT_HOLDER", scan135::LoadPrompt::InsertHolder,
               "Push the holder into the slot until the scanner takes it.");

    nb::enum_<device::Event>(m, "Event", "Kinds of device events (buttons and holder insertion).")
        .value("HOLDER_INSERTED", device::Event::HolderInserted, "The holder sensor triggered.")
        .value("POSITIVE_BUTTON", device::Event::PositiveButton, "The positive film button.")
        .value("NEGATIVE_BUTTON", device::Event::NegativeButton, "The negative film button.")
        .value("CUSTOM_BUTTON", device::Event::CustomButton, "The custom button.")
        .value("EJECT_BUTTON", device::Event::EjectButton, "The eject button.")
        .value("UNKNOWN", device::Event::Unknown, "Any other event code.");

    // ---- ScanRequest -----------------------------------------------------
    nb::class_<ScanRequest>(m, "ScanRequest",
                            "What to scan.\n\n"
                            "``lines`` counts output lines from the holder head, 1 to ``HOLDER_INCHES * dpi``; "
                            "see :meth:`whole_holder`. Invalid requests are reported by :func:`plan` and the "
                            "scan functions, before the device is touched.")
        .def(
            "__init__",
            [](ScanRequest* self, unsigned dpi, std::size_t lines, FilmMode film, bool infrared) {
                new (self) ScanRequest{dpi, film, infrared, lines};
            },
            nb::arg("dpi") = 600U, nb::arg("lines") = std::size_t{0}, nb::kw_only(),
            nb::arg("film") = FilmMode::Positive, nb::arg("infrared") = false)
        .def_static(
            "whole_holder",
            [](unsigned dpi, FilmMode film, bool infrared) {
                return ScanRequest{dpi, film, infrared, std::size_t{kHolderInches} * dpi};
            },
            nb::arg("dpi") = 600U, nb::kw_only(), nb::arg("film") = FilmMode::Positive,
            nb::arg("infrared") = false, "A request for the whole holder (``HOLDER_INCHES`` inches).")
        .def_rw("dpi", &ScanRequest::dpi, "600, 1200, 1800, 2400, 3600 or 7200 (see ``SUPPORTED_DPI``).")
        .def_rw("lines", &ScanRequest::lines, "Output lines wanted, from the holder head.")
        .def_rw("film", &ScanRequest::film, "Positive or negative film.")
        .def_rw("infrared", &ScanRequest::infrared, "Add an IR channel (a second exposure per line).")
        .def("__repr__", &request_repr)
        .def(
            "__eq__",
            [](const ScanRequest& a, const ScanRequest& b) {
                return a.dpi == b.dpi && a.lines == b.lines && a.film == b.film && a.infrared == b.infrared;
            },
            nb::is_operator())
        .def("__getstate__", [](const ScanRequest& r) { return std::make_tuple(r.dpi, r.lines, r.film, r.infrared); })
        .def("__setstate__",
             [](ScanRequest& r, const std::tuple<unsigned, std::size_t, FilmMode, bool>& s) {
                 new (&r) ScanRequest{std::get<0>(s), std::get<2>(s), std::get<3>(s), std::get<1>(s)};
             })
        .def("__copy__", [](const ScanRequest& r) { return r; })
        .def("__deepcopy__", [](const ScanRequest& r, nb::handle /*memo*/) { return r; }, nb::arg("memo"));

    // A mutable value type: equality, but no hash (as a dataclass with eq=True).
    nb::type<ScanRequest>().attr("__hash__") = nb::none();

    // ---- ScanGeometry / ScanPlan ----------------------------------------
    nb::class_<ScanGeometry>(m, "ScanGeometry", "Horizontal window and resolution of a scan mode (read-only).")
        .def_ro("dpi", &ScanGeometry::dpi, "Requested resolution (vertical = motor resolution).")
        .def_ro("transfer_dpi", &ScanGeometry::transfer_dpi, "Horizontal resolution of the transferred line.")
        .def_ro("start_pixel", &ScanGeometry::start_pixel, "First sensor pixel of the window.")
        .def_ro("end_pixel", &ScanGeometry::end_pixel, "End sensor pixel of the window.")
        .def_ro("staggered", &ScanGeometry::staggered, "Both staggered CCD rows are read (7200 dpi).")
        .def_ro("transfer_pixels", &ScanGeometry::transfer_pixels, "Pixels per transferred line.")
        .def_ro("output_pixels", &ScanGeometry::output_pixels, "Pixels per line after horizontal scaling.")
        .def_prop_ro(
            "needs_horizontal_scaling", [](const ScanGeometry& g) { return g.needs_horizontal_scaling(); },
                     "Whether the transferred line is scaled down (2400 dpi).")
        .def("__repr__", [](const ScanGeometry& g) {
            return nb::str("ScanGeometry(dpi={}, transfer_dpi={}, transfer_pixels={}, output_pixels={})")
                .format(g.dpi, g.transfer_dpi, g.transfer_pixels, g.output_pixels);
        });

    nb::class_<ScanPlan>(m, "ScanPlan",
                         "Everything computed for one scan, without device access (read-only). From :func:`plan`.")
        .def_prop_ro(
            "request", [](const ScanPlan& p) { return p.request; }, "The request it was made for (a copy).")
        .def_ro("geometry", &ScanPlan::geometry, "Horizontal window and widths.")
        .def_ro("exposures", &ScanPlan::exposures, "1, or 2 for IR scans.")
        .def_ro("stream_lines", &ScanPlan::stream_lines, "Raw lines read from the scanner.")
        .def_prop_ro(
            "stream_bytes", [](const ScanPlan& p) { return p.stream_bytes(); }, "Bytes of the raw stream.")
        .def_prop_ro(
            "width", [](const ScanPlan& p) { return p.geometry.output_pixels; }, "Pixels per output line.")
        .def_prop_ro(
            "channels", [](const ScanPlan& p) { return device::scan_channels(p); },
            "Samples per pixel: 3 (R, G, B) or 4 (R, G, B, IR).")
        .def_prop_ro(
            "shape",
            [](const ScanPlan& p) {
                return std::make_tuple(p.request.lines, p.geometry.output_pixels, device::scan_channels(p));
            },
            "Shape of the scanned image as a numpy array: (lines, width, channels).")
        .def_prop_ro(
            "model_file_mode", [](const ScanPlan& p) { return device::model_file_mode(p.request); },
            "The model file section of the mode, e.g. ``'Positive/Color/1200'``.")
        .def("__repr__", [](const ScanPlan& p) {
            return nb::str("ScanPlan(request={}, shape={!r})")
                .format(request_repr(p.request),
                        nb::make_tuple(p.request.lines, p.geometry.output_pixels, device::scan_channels(p)));
        });

    m.def("plan", &scan135::Scanner::plan, nb::arg("request"),
          "Plans a scan without device access.\n\n"
          "Raises:\n    ValueError: for an unsupported request (resolution, line count).");
    m.def(
        "is_supported_dpi", [](unsigned dpi) { return scan135::genesys::is_supported_dpi(dpi); }, nb::arg("dpi"),
          "Whether the library scans at this resolution.");

    // ---- Calibration -----------------------------------------------------
    nb::class_<device::LevelStats>(m, "LevelStats", "Per-channel level summary of a calibration read (read-only).")
        .def_prop_ro(
            "mean", [](const device::LevelStats& s) { return to_tuple(s.mean); }, "Mean per channel.")
        .def_prop_ro(
            "deviation", [](const device::LevelStats& s) { return to_tuple(s.deviation); },
            "Relative standard deviation per channel.")
        .def("__repr__", &stats_repr);

    using device::CalibrationResult;
    nb::class_<CalibrationResult>(m, "Calibration",
                                  "Result of a calibration, reusable for scans in the same mode (read-only).\n\n"
                                  "The lamp and sensor drift with temperature: do not keep one for long.")
        .def_prop_ro(
            "mode", [](const CalibrationResult& c) { return c.mode; },
            "Resolution, film and IR mode (``lines`` is not used; a copy).")
        .def_prop_ro(
            "infrared", [](const CalibrationResult& c) { return c.infrared(); },
            "Whether this is an IR (toggle) mode calibration.")
        .def_prop_ro(
            "gain_codes", [](const CalibrationResult& c) { return to_tuple(c.gain_codes); }, "AFE gain codes.")
        .def_prop_ro(
            "scan_offsets", [](const CalibrationResult& c) { return to_tuple(c.scan_offsets); },
            "AFE offsets of the white read and the scan.")
        .def_prop_ro(
            "dark_offsets", [](const CalibrationResult& c) { return to_tuple(c.dark_offsets); },
            "AFE offsets of the dark read.")
        .def_prop_ro(
            "zero_offsets", [](const CalibrationResult& c) { return to_tuple(c.zero_offsets); },
            "AFE offsets for black 0 with the gains.")
        .def_ro("dark", &CalibrationResult::dark, "Dark shading read.")
        .def_ro("white", &CalibrationResult::white, "White read with the dark table.")
        .def_ro("verification", &CalibrationResult::verification,
                "White read with half the final gains (expect PIXELGAIN / 2, flat).")
        .def_ro("ir_dark", &CalibrationResult::ir_dark, "IR modes: dark read of the IR exposure.")
        .def_ro("ir_white", &CalibrationResult::ir_white, "IR modes: white read of the IR exposure.")
        .def_ro("ir_verification", &CalibrationResult::ir_verification,
                "IR modes: verification of the IR exposure.")
        .def("__repr__", [](const CalibrationResult& c) {
            return nb::str("Calibration(mode={}, gain_codes={!r})").format(request_repr(c.mode), to_tuple(c.gain_codes));
        });

    // ---- ScanReport ------------------------------------------------------
    using device::ScanReport;
    nb::class_<ScanReport>(m, "ScanReport", "Result of a scan (read-only).")
        .def_ro("calibration", &ScanReport::calibration, "The calibration used: new, or the one passed in.")
        .def_ro("raw_lines", &ScanReport::raw_lines, "Lines read from the scanner.")
        .def_ro("output_lines", &ScanReport::output_lines, "Aligned lines delivered.")
        .def_ro("status_after", &ScanReport::status_after, "Status register 0x101 after the end-of-scan command.")
        .def_ro("status_home", &ScanReport::status_home, "Status register 0x101 once the holder is home again.")
        .def("__repr__", [](const ScanReport& r) {
            return nb::str("ScanReport(output_lines={}, raw_lines={}, status_after=0x{:02X}, status_home=0x{:02X})")
                .format(r.output_lines, r.raw_lines, r.status_after, r.status_home);
        });

    // ---- DeviceEvent -----------------------------------------------------
    using device::DeviceEvent;
    nb::class_<DeviceEvent>(m, "DeviceEvent", "A button press or holder insertion (read-only).")
        .def_ro("kind", &DeviceEvent::kind, "What happened.")
        .def_ro("code", &DeviceEvent::code, "The raw event byte.")
        .def("__str__", [](const DeviceEvent& e) { return std::string(device::to_string(e.kind)); })
        .def("__repr__",
             [](const DeviceEvent& e) {
                 return nb::str("DeviceEvent(kind={!r}, code=0x{:02X})").format(e.kind, e.code);
             })
        .def(
            "__eq__", [](const DeviceEvent& a, const DeviceEvent& b) { return a.kind == b.kind && a.code == b.code; },
            nb::is_operator())
        .def("__hash__", [](const DeviceEvent& e) { return nb::hash(nb::make_tuple(e.kind, e.code)); });
    m.def(
        "decode_event", [](std::uint8_t code) { return device::decode_event(code); }, nb::arg("code"),
        "Decodes a raw event byte.");
}

} // namespace scan135py
