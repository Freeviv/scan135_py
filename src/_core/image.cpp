// Post-processing of scans: IR dust removal, frame finding and splitting, holder type.
//
// The library's streaming filters report their output through callbacks that
// run inside push()/finish(). Here those callbacks collect the lines, and
// push()/finish() return them: no Python code runs while the GIL is released.

#include "common.hpp"

#include "scan135/image/dust.hpp"
#include "scan135/image/frames.hpp"
#include "scan135/image/holder_code.hpp"

#include <nanobind/stl/pair.h>
#include <nanobind/stl/tuple.h>
#include <nanobind/stl/vector.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace scan135py {

namespace {

namespace img = scan135::image;

using LineList = nb::typed<nb::list, LineArray>;
using FrameLineList = nb::typed<nb::list, std::tuple<std::size_t, LineArray>>;

/** Moves collected lines into a Python list of (pixels, channels) arrays. Needs the GIL. */
auto to_list(std::vector<Samples>& lines, std::size_t channels) -> LineList
{
    nb::list out;
    for (Samples& line : lines) {
        out.append(to_line_array(std::move(line), channels));
    }
    lines.clear();
    return LineList(std::move(out));
}

class PyDustRemover {
public:
    PyDustRemover(std::size_t width, const img::DustOptions& options)
        : width_(width), remover_(width, options, [this](const img::Line& line) { pending_.push_back(line); })
    {
    }

    auto push(const InArray& rgbi) -> LineList
    {
        const std::size_t size = width_ * 4;
        const std::uint16_t* line = line_data(rgbi, size, "line");
        const auto lock = busy_.acquire();
        {
            nb::gil_scoped_release release;
            remover_.push(line, size);
        }
        return to_list(pending_, 3);
    }

    auto finish() -> LineList
    {
        const auto lock = busy_.acquire();
        {
            nb::gil_scoped_release release;
            remover_.finish();
        }
        return to_list(pending_, 3);
    }

    [[nodiscard]] auto delay() const -> std::size_t { return remover_.delay(); }
    [[nodiscard]] auto stats() const -> img::DustStats { return remover_.stats(); }
    [[nodiscard]] auto width() const -> std::size_t { return width_; }

private:
    std::size_t width_;
    std::vector<Samples> pending_; // declared before remover_, whose callback fills it
    img::DustRemover remover_;
    Exclusive busy_;
};

class PyFrameFinder {
public:
    PyFrameFinder(std::size_t width, std::size_t channels, unsigned dpi, const img::FrameOptions& options)
        : width_(width), channels_(channels), finder_(width, channels, dpi, options)
    {
    }

    void push(const InArray& line)
    {
        const std::size_t size = width_ * channels_;
        const std::uint16_t* data = line_data(line, size, "line");
        const auto lock = busy_.acquire();
        nb::gil_scoped_release release;
        finder_.push(data, size);
    }

    void push_image(const InArray& image)
    {
        const std::size_t per_line = width_ * channels_;
        if (image.size() % per_line != 0) {
            throw nb::value_error(("an image of " + std::to_string(image.size()) +
                                   " samples is not a whole number of lines of " + std::to_string(per_line))
                                      .c_str());
        }
        const auto lock = busy_.acquire();
        const std::uint16_t* data = image.data();
        const std::size_t lines = image.size() / per_line;
        nb::gil_scoped_release release;
        for (std::size_t i = 0; i < lines; ++i) {
            finder_.push(data + i * per_line, per_line);
        }
    }

    auto finish() -> img::FrameLayout
    {
        const auto lock = busy_.acquire();
        nb::gil_scoped_release release;
        return finder_.finish();
    }

private:
    std::size_t width_;
    std::size_t channels_;
    img::FrameFinder finder_;
    Exclusive busy_;
};

class PyFrameSplitter {
public:
    PyFrameSplitter(std::size_t width, std::size_t channels, std::vector<img::Frame> frames)
        : width_(width), channels_(channels),
          splitter_(width, channels, std::move(frames),
                    [this](std::size_t frame, const img::Line& line) { pending_.emplace_back(frame, line); })
    {
    }

    auto push(const InArray& line) -> FrameLineList
    {
        const std::size_t size = width_ * channels_;
        const std::uint16_t* data = line_data(line, size, "line");
        const auto lock = busy_.acquire();
        {
            nb::gil_scoped_release release;
            splitter_.push(data, size);
        }
        nb::list out;
        for (auto& [frame, part] : pending_) {
            out.append(nb::make_tuple(frame, to_line_array(std::move(part), channels_)));
        }
        pending_.clear();
        return FrameLineList(std::move(out));
    }

    [[nodiscard]] auto lines() const -> std::size_t { return splitter_.lines(); }

private:
    std::size_t width_;
    std::size_t channels_;
    std::vector<std::pair<std::size_t, Samples>> pending_; // declared before splitter_, whose callback fills it
    img::FrameSplitter splitter_;
    Exclusive busy_;
};

auto frame_repr(const img::Frame& f) -> nb::str
{
    return nb::str("Frame(x={}, y={}, width={}, height={}, empty={!r})").format(f.x, f.y, f.width, f.height, f.empty);
}

auto read_holder_code(const InArray& lines, unsigned dpi) -> img::HolderCode
{
    if (lines.ndim() != 3) {
        throw nb::value_error("expected the first lines of a scan as a (lines, width, channels) array");
    }
    const std::size_t count = lines.shape(0);
    const std::size_t pixels = lines.shape(1);
    const std::size_t channels = lines.shape(2);
    const std::size_t per_line = pixels * channels;
    const std::uint16_t* data = lines.data();
    nb::gil_scoped_release release;
    std::vector<img::Line> copy;
    copy.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        copy.emplace_back(data + i * per_line, data + (i + 1) * per_line);
    }
    return img::read_holder_code(copy, pixels, channels, dpi);
}

} // namespace

void bind_image(nb::module_& m)
{
    // ---- dust removal ----------------------------------------------------
    nb::class_<img::DustOptions>(m, "DustOptions",
                                 "Parameters of the IR dust removal. :meth:`for_dpi` gives the defaults for a "
                                 "resolution.")
        .def(
            "__init__",
            [](img::DustOptions* self, std::size_t radius, double threshold, img::Sample min_drop,
               double dense_fraction, double opaque, std::size_t grow, std::size_t search,
               img::Sample min_film_level) {
                new (self) img::DustOptions{radius, threshold, min_drop, dense_fraction,
                                            opaque, grow,      search,   min_film_level};
            },
            nb::kw_only(), nb::arg("radius") = img::DustOptions{}.radius,
            nb::arg("threshold") = img::DustOptions{}.threshold, nb::arg("min_drop") = img::DustOptions{}.min_drop,
            nb::arg("dense_fraction") = img::DustOptions{}.dense_fraction,
            nb::arg("opaque") = img::DustOptions{}.opaque, nb::arg("grow") = img::DustOptions{}.grow,
            nb::arg("search") = img::DustOptions{}.search,
            nb::arg("min_film_level") = img::DustOptions{}.min_film_level)
        .def_static(
            "for_dpi", [](unsigned dpi) { return img::dust_options_for(dpi); }, nb::arg("dpi"),
            "Defaults for a scan resolution: radius about 0.3 mm, search twice the radius.")
        .def_rw("radius", &img::DustOptions::radius, "Closing radius in pixels: finds defects up to ~2 * radius wide.")
        .def_rw("threshold", &img::DustOptions::threshold, "IR below this fraction of the clean level is a defect.")
        .def_rw("min_drop", &img::DustOptions::min_drop, "... and at least this far below the clean level.")
        .def_rw("dense_fraction", &img::DustOptions::dense_fraction,
                "Above this defect share around a pixel it is divided, not filled.")
        .def_rw("opaque", &img::DustOptions::opaque, "In dense areas, below this transmission a pixel is filled anyway.")
        .def_rw("grow", &img::DustOptions::grow, "Mask growth in pixels.")
        .def_rw("search", &img::DustOptions::search, "How far to look for clean pixels when filling.")
        .def_rw("min_film_level", &img::DustOptions::min_film_level,
                "Clean IR below this is no film (holder, mask): left alone.")
        .def("__repr__", [](const img::DustOptions& o) {
            return nb::str("DustOptions(radius={}, threshold={!r}, min_drop={}, dense_fraction={!r}, opaque={!r}, "
                           "grow={}, search={}, min_film_level={})")
                .format(o.radius, o.threshold, o.min_drop, o.dense_fraction, o.opaque, o.grow, o.search,
                        o.min_film_level);
        })
        .def(
            "__eq__", [](const img::DustOptions& a, const img::DustOptions& b) { return a == b; }, nb::is_operator())
        .def("__copy__", [](const img::DustOptions& o) { return o; })
        .def(
            "__deepcopy__", [](const img::DustOptions& o, nb::handle /*memo*/) { return o; }, nb::arg("memo"));

    // A mutable value type: equality, but no hash (as a dataclass with eq=True).
    nb::type<img::DustOptions>().attr("__hash__") = nb::none();

    nb::class_<img::DustStats>(m, "DustStats", "What the dust removal did (read-only).")
        .def_ro("pixels", &img::DustStats::pixels, "All pixels.")
        .def_ro("film", &img::DustStats::film, "Pixels whose clean IR level shows film.")
        .def_ro("defects", &img::DustStats::defects, "Pixels in the (grown) defect mask.")
        .def_ro("attenuated", &img::DustStats::attenuated, "Defect pixels in dense areas corrected by division.")
        .def_ro("filled", &img::DustStats::filled, "Defect pixels filled from neighbours.")
        .def_ro("unresolved", &img::DustStats::unresolved, "Defect pixels left as they were.")
        .def_prop_ro(
            "defect_fraction", [](const img::DustStats& s) { return s.defect_fraction(); },
            "defects / film. Colour film stays well under 1 %; tens of percent mean the IR channel\n"
            "shows the picture (silver black-and-white film, Kodachrome).")
        .def("__repr__", [](const img::DustStats& s) {
            return nb::str("DustStats(film={}, defects={}, filled={}, attenuated={}, unresolved={}, "
                           "defect_fraction={:.4f})")
                .format(s.film, s.defects, s.filled, s.attenuated, s.unresolved, s.defect_fraction());
        });

    nb::class_<PyDustRemover>(
        m, "DustRemover",
        "Streaming IR dust and scratch removal: R, G, B, IR lines in, cleaned R, G, B lines out.\n\n"
        "Only for film that is transparent to IR (colour negatives, slides, chromogenic black-and-white).\n"
        "Each pushed line comes out :attr:`delay` lines later; :meth:`finish` emits the rest.")
        .def(
            "__init__",
            [](PyDustRemover* self, std::size_t width, const img::DustOptions* options, unsigned dpi) {
                if (options == nullptr && dpi == 0) {
                    throw nb::value_error("give the scan resolution (dpi) or explicit options");
                }
                new (self) PyDustRemover(width, options != nullptr ? *options : img::dust_options_for(dpi));
            },
            nb::arg("width"), nb::kw_only(), nb::arg("options").none() = nb::none(), nb::arg("dpi") = 0,
            "Args:\n"
            "    width: pixels per line.\n"
            "    options: parameters; default: ``DustOptions.for_dpi(dpi)``.\n"
            "    dpi: the scan resolution, for the default options.")
        .def("push", &PyDustRemover::push, nb::arg("line"),
             "Feeds the next R, G, B, IR line (``width * 4`` samples).\n\n"
             "Returns:\n    The cleaned ``(width, 3)`` lines that became ready (often none or one).")
        .def("finish", &PyDustRemover::finish, "Returns the remaining cleaned lines.")
        .def_prop_ro("delay", &PyDustRemover::delay, "Lines a pushed line waits before it comes out.")
        .def_prop_ro("stats", &PyDustRemover::stats, "Counts over the lines emitted so far.")
        .def_prop_ro("width", &PyDustRemover::width, "Pixels per line.");

    // ---- holder type -----------------------------------------------------
    nb::enum_<img::HolderType>(m, "HolderType", "Holder types the code holes identify.")
        .value("UNKNOWN", img::HolderType::Unknown, "No holder found, or an unknown code.")
        .value("FILM_STRIP", img::HolderType::FilmStrip, "6-frame 35 mm strip holder.")
        .value("MOUNTED_SLIDE", img::HolderType::MountedSlide, "Holder for 4 mounted slides.");

    nb::class_<img::HolderCode>(m, "HolderCode", "The code holes read from a scan (read-only).")
        .def_ro("holder_found", &img::HolderCode::holder_found, "Whether the holder's top edge was found.")
        .def_ro("top_line", &img::HolderCode::top_line, "Line of the holder's top edge.")
        .def_prop_ro(
            "holes", [](const img::HolderCode& c) { return to_tuple(c.holes); },
            "True = hole open; index 0 is the rightmost in the output.")
        .def_prop_ro(
            "holder_type", [](const img::HolderCode& c) { return img::classify_holder(c); }, "The holder type.")
        .def("__repr__", [](const img::HolderCode& c) {
            return nb::str("HolderCode(holder_found={!r}, top_line={}, holes={!r})")
                .format(c.holder_found, c.top_line, to_tuple(c.holes));
        });

    m.def("read_holder_code", &read_holder_code, nb::arg("lines"), nb::arg("dpi"),
          "Reads the holder's code holes from the first lines of a scan.\n\n"
          "Args:\n"
          "    lines: ``(lines, width, channels)`` array from the start of a scan, as delivered.\n"
          "    dpi: the scan resolution.");

    // ---- frames ----------------------------------------------------------
    nb::class_<img::Frame>(m, "Frame",
                           "A frame in scan pixels: columns ``[x, x + width)``, lines ``[y, y + height)``.\n\n"
                           "``image[frame.slices]`` cuts it out of a ``(lines, width, channels)`` array.")
        .def(
            "__init__",
            [](img::Frame* self, std::size_t x, std::size_t y, std::size_t width, std::size_t height, bool empty) {
                new (self) img::Frame{x, y, width, height, empty};
            },
            nb::arg("x"), nb::arg("y"), nb::arg("width"), nb::arg("height"), nb::kw_only(),
            nb::arg("empty") = false)
        .def_ro("x", &img::Frame::x, "First column.")
        .def_ro("y", &img::Frame::y, "First line.")
        .def_ro("width", &img::Frame::width, "Columns.")
        .def_ro("height", &img::Frame::height, "Lines.")
        .def_ro("empty", &img::Frame::empty, "The window holds no film.")
        .def_prop_ro(
            "slices",
            [](const img::Frame& f) {
                const auto slice = [](std::size_t start, std::size_t length) {
                    const nb::object begin = nb::cast(start);
                    const nb::object end = nb::cast(start + length);
                    return nb::steal(PySlice_New(begin.ptr(), end.ptr(), nullptr));
                };
                return nb::typed<nb::tuple, nb::slice, nb::slice>(
                    nb::make_tuple(slice(f.y, f.height), slice(f.x, f.width)));
            },
            "``(lines, columns)`` slices for numpy indexing.")
        .def("__repr__", &frame_repr)
        .def(
            "__eq__", [](const img::Frame& a, const img::Frame& b) { return a == b; }, nb::is_operator())
        .def("__hash__",
             [](const img::Frame& f) { return nb::hash(nb::make_tuple(f.x, f.y, f.width, f.height, f.empty)); });

    nb::class_<img::FrameLayout>(m, "FrameLayout", "What :class:`FrameFinder` found (read-only).")
        .def_ro("holder", &img::FrameLayout::holder, "The holder type.")
        .def_ro("frames", &img::FrameLayout::frames, "The windows, top to bottom (including empty ones).")
        .def("__repr__", [](const img::FrameLayout& l) {
            return nb::str("FrameLayout(holder={!r}, frames={!r})").format(l.holder, nb::cast(l.frames));
        });

    nb::class_<PyFrameFinder>(m, "FrameFinder",
                              "Finds the frames of a whole-holder scan, line by line.\n\n"
                              "Keeps only a 200 dpi brightness map (about 4 MB for a whole holder).")
        .def(
            "__init__",
            [](PyFrameFinder* self, std::size_t width, std::size_t channels, unsigned dpi, double inset_mm) {
                img::FrameOptions options;
                options.inset_mm = inset_mm;
                new (self) PyFrameFinder(width, channels, dpi, options);
            },
            nb::arg("width"), nb::arg("channels"), nb::arg("dpi"), nb::kw_only(),
            nb::arg("inset_mm") = img::FrameOptions{}.inset_mm,
            "Args:\n"
            "    width: pixels per line.\n"
            "    channels: samples per pixel (1 to 4).\n"
            "    dpi: the scan resolution.\n"
            "    inset_mm: each frame is shrunk by this much on every side.")
        .def("push", &PyFrameFinder::push, nb::arg("line"), "Feeds the next line (``width * channels`` samples).")
        .def("push_image", &PyFrameFinder::push_image, nb::arg("image"),
             "Feeds whole lines at once, e.g. a ``(lines, width, channels)`` array.")
        .def("finish", &PyFrameFinder::finish, "Finds the frames in the lines fed so far. Call it once.");

    nb::class_<PyFrameSplitter>(m, "FrameSplitter",
                                "Cuts frames out of a scan, line by line. Frames must not overlap vertically.")
        .def(nb::init<std::size_t, std::size_t, std::vector<img::Frame>>(), nb::arg("width"), nb::arg("channels"),
             nb::arg("frames"))
        .def("push", &PyFrameSplitter::push, nb::arg("line"),
             "Feeds the next scan line.\n\n"
             "Returns:\n"
             "    ``(index, line)`` pairs: index into ``frames``, and the ``(frame.width, channels)`` part.")
        .def_prop_ro("lines", &PyFrameSplitter::lines, "Scan lines fed so far.");
}

} // namespace scan135py
