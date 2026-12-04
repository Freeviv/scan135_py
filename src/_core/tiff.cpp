// 16-bit TIFF writer and reader (scan135::tiff), bound to file paths.

#include "common.hpp"
#include "io.hpp"

#include "scan135/image/tiff_reader.hpp"
#include "scan135/image/tiff_writer.hpp"

#include <nanobind/stl/filesystem.h>
#include <nanobind/stl/optional.h>
#include <nanobind/stl/string.h>
#include <nanobind/stl/tuple.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

namespace scan135py {

namespace {

using scan135::image::TiffCompression;
using scan135::image::TiffFormat;
using scan135::image::TiffInfo;

class PyTiffWriter {
public:
    PyTiffWriter(const std::filesystem::path& path, const TiffFormat& format) : file_(path), format_(format)
    {
        try {
            writer_.emplace(file_.stream(), format_);
        }
        catch (...) {
            file_.discard();
            throw;
        }
        big_tiff_ = writer_->big_tiff();
    }

    void write_line(const InArray& line)
    {
        const Samples samples = to_samples(line, line_samples(), "line");
        const auto lock = busy_.acquire();
        auto& writer = open_writer();
        nb::gil_scoped_release release;
        writer.write_line(samples);
    }

    void write(const InArray& image)
    {
        const std::size_t per_line = line_samples();
        if (image.size() % per_line != 0) {
            throw nb::value_error(("an image of " + std::to_string(image.size()) +
                                   " samples is not a whole number of lines of " + std::to_string(per_line))
                                      .c_str());
        }
        const auto lock = busy_.acquire();
        auto& writer = open_writer();
        const std::uint16_t* data = image.data();
        const std::size_t lines = image.size() / per_line;
        nb::gil_scoped_release release;
        Samples line(per_line);
        for (std::size_t i = 0; i < lines; ++i) {
            std::copy(data + i * per_line, data + (i + 1) * per_line, line.begin());
            writer.write_line(line);
        }
    }

    void finish()
    {
        const auto lock = busy_.acquire();
        auto& writer = open_writer();
        {
            nb::gil_scoped_release release;
            writer.finish();
        }
        lines_written_ = writer.lines_written();
        writer_.reset();
        file_.close();
    }

    void abort()
    {
        if (writer_) {
            lines_written_ = writer_->lines_written();
            writer_.reset();
        }
        file_.discard();
    }

    // Bound directly: no noexcept on these (plain member function pointers).
    [[nodiscard]] auto closed() const -> bool { return !writer_.has_value(); }
    [[nodiscard]] auto format() const -> const TiffFormat& { return format_; }
    [[nodiscard]] auto path() const -> std::filesystem::path { return file_.path(); }
    [[nodiscard]] auto lines_written() const -> std::uint32_t
    {
        return writer_ ? writer_->lines_written() : lines_written_;
    }
    [[nodiscard]] auto big_tiff() const -> bool { return big_tiff_; }

private:
    [[nodiscard]] auto line_samples() const noexcept -> std::size_t
    {
        return std::size_t{format_.width} * format_.channels;
    }

    auto open_writer() -> scan135::image::TiffWriter&
    {
        if (!writer_) {
            throw nb::value_error("operation on a closed TIFF writer");
        }
        return *writer_;
    }

    OutputFile file_; // declared before writer_: the writer refers to its stream
    TiffFormat format_;
    std::optional<scan135::image::TiffWriter> writer_;
    std::uint32_t lines_written_{};
    bool big_tiff_{};
    Exclusive busy_;
};

class PyTiffReader {
public:
    explicit PyTiffReader(const std::filesystem::path& path) : file_(path)
    {
        reader_.emplace(file_.stream());
        info_ = reader_->info();
    }

    [[nodiscard]] auto info() const -> TiffInfo { return info_; }

    auto read_line() -> std::optional<LineArray>
    {
        const auto lock = busy_.acquire();
        auto& reader = open_reader();
        Samples line;
        bool more = false;
        {
            nb::gil_scoped_release release;
            more = reader.read_line(line);
        }
        if (!more) {
            return std::nullopt;
        }
        return to_line_array(std::move(line), info_.channels);
    }

    auto next() -> LineArray
    {
        auto line = read_line();
        if (!line) {
            throw nb::stop_iteration();
        }
        return std::move(*line);
    }

    auto read() -> ImageArray
    {
        const auto lock = busy_.acquire();
        auto& reader = open_reader();
        const std::size_t lines = info_.height - reader.lines_read();
        ImageBuffer image(lines, info_.width, info_.channels);
        {
            nb::gil_scoped_release release;
            Samples line;
            for (std::size_t i = 0; i < lines && reader.read_line(line); ++i) {
                image.set_line(i, line);
            }
        }
        return image.release();
    }

    [[nodiscard]] auto lines_read() const -> std::uint32_t { return reader_ ? reader_->lines_read() : 0; }

    void close()
    {
        const auto lock = busy_.acquire();
        reader_.reset();
        file_.close();
    }

    [[nodiscard]] auto closed() const -> bool { return !reader_.has_value(); }

private:
    auto open_reader() -> scan135::image::TiffReader&
    {
        if (!reader_) {
            throw nb::value_error("operation on a closed TIFF reader");
        }
        return *reader_;
    }

    InputFile file_; // declared before reader_: the reader refers to its stream
    std::optional<scan135::image::TiffReader> reader_;
    TiffInfo info_;
    Exclusive busy_;
};

auto make_format(std::uint32_t width, std::uint32_t height, std::uint16_t channels, unsigned dpi,
                 TiffCompression compression, int deflate_level, bool big_tiff, std::string software) -> TiffFormat
{
    TiffFormat format;
    format.width = width;
    format.height = height;
    format.channels = channels;
    format.dpi = dpi;
    format.compression = compression;
    format.deflate_level = deflate_level;
    format.big_tiff = big_tiff;
    format.software = std::move(software);
    return format;
}

} // namespace

void bind_tiff(nb::module_& m)
{
    nb::enum_<TiffCompression>(m, "TiffCompression", "Compression of TIFF strips.")
        .value("NONE", TiffCompression::None, "Uncompressed.")
        .value("DEFLATE", TiffCompression::Deflate, "zlib (Adobe Deflate) with the horizontal predictor.");

    nb::class_<TiffInfo>(m, "TiffInfo", "What a TIFF file holds (read-only).")
        .def_ro("width", &TiffInfo::width, "Pixels per line.")
        .def_ro("height", &TiffInfo::height, "Lines.")
        .def_ro("channels", &TiffInfo::channels, "Samples per pixel: 1, 3 or 4.")
        .def_ro("dpi", &TiffInfo::dpi, "Horizontal resolution in dpi, 0 if the file has none.")
        .def_ro("big_tiff", &TiffInfo::big_tiff, "BigTIFF layout.")
        .def_ro("compression", &TiffInfo::compression, "Strip compression.")
        .def_prop_ro(
            "shape", [](const TiffInfo& i) { return std::make_tuple(i.height, i.width, i.channels); },
            "Shape of the image as a numpy array: (height, width, channels).")
        .def("__repr__", [](const TiffInfo& i) {
            return nb::str("TiffInfo(width={}, height={}, channels={}, dpi={}, compression={!r}, big_tiff={!r})")
                .format(i.width, i.height, i.channels, i.dpi, i.compression, i.big_tiff);
        });

    nb::class_<PyTiffWriter>(
        m, "TiffWriter",
        "Writes a 16-bit TIFF image line by line (little-endian, chunky samples).\n\n"
        "1 channel is greyscale, 3 RGB, 4 RGB plus IR as an extra sample (RGBI). BigTIFF is chosen\n"
        "automatically when the file could pass 4 GiB.\n\n"
        "As a context manager it calls :meth:`finish` on success and :meth:`abort` on an exception.\n"
        "Without :meth:`finish` the file has no directory and no reader can open it.")
        .def(
            "__init__",
            [](PyTiffWriter* self, const std::filesystem::path& path, std::uint32_t width, std::uint32_t height,
               std::uint16_t channels, unsigned dpi, TiffCompression compression, int deflate_level, bool big_tiff,
               std::string software) {
                new (self) PyTiffWriter(path, make_format(width, height, channels, dpi, compression, deflate_level,
                                                          big_tiff, std::move(software)));
            },
            nb::arg("path"), nb::arg("width"), nb::arg("height"), nb::arg("channels") = 3, nb::kw_only(),
            nb::arg("dpi") = 0, nb::arg("compression") = TiffCompression::Deflate, nb::arg("deflate_level") = 1,
            nb::arg("big_tiff") = false, nb::arg("software") = "scan135")
        .def("write_line", &PyTiffWriter::write_line, nb::arg("line"),
             "Writes the next line: ``width * channels`` samples, e.g. a ``(width, channels)`` array.")
        .def("write", &PyTiffWriter::write, nb::arg("image"),
             "Writes whole lines at once, e.g. a ``(lines, width, channels)`` array.")
        .def("finish", &PyTiffWriter::finish,
             "Writes the last strip and the directory and closes the file.\n\n"
             "Raises:\n    RuntimeError: unless exactly ``height`` lines were written.")
        .def("abort", &PyTiffWriter::abort, "Closes and deletes the incomplete file.")
        .def_prop_ro("closed", &PyTiffWriter::closed, "Whether :meth:`finish` or :meth:`abort` was called.")
        .def_prop_ro("path", &PyTiffWriter::path, "The file.")
        .def_prop_ro("width", [](const PyTiffWriter& w) { return w.format().width; }, "Pixels per line.")
        .def_prop_ro("height", [](const PyTiffWriter& w) { return w.format().height; }, "Lines.")
        .def_prop_ro("channels", [](const PyTiffWriter& w) { return w.format().channels; }, "Samples per pixel.")
        .def_prop_ro("lines_written", &PyTiffWriter::lines_written, "Lines written so far.")
        .def_prop_ro("big_tiff", &PyTiffWriter::big_tiff, "Whether the file is a BigTIFF.")
        .def("__enter__", [](PyTiffWriter& self) -> PyTiffWriter& { return self; }, nb::rv_policy::reference)
        .def(
            "__exit__",
            [](PyTiffWriter& self, nb::handle exc_type, nb::handle /*value*/, nb::handle /*traceback*/) {
                if (!exc_type.is_none()) {
                    self.abort();
                }
                else if (!self.closed()) {
                    self.finish();
                }
            },
            nb::arg("exc_type").none(), nb::arg("exc_value").none(), nb::arg("traceback").none());

    nb::class_<PyTiffReader>(m, "TiffReader",
                             "Reads a 16-bit TIFF image as scan135 writes it, line by line.\n\n"
                             "Little-endian classic TIFF or BigTIFF, 16-bit chunky samples (1, 3 or 4) in "
                             "strips, uncompressed or deflate. Iterating yields ``(width, channels)`` arrays.\n\n"
                             "Raises:\n    FileFormatError: another kind of file or TIFF layout.")
        .def(nb::init<const std::filesystem::path&>(), nb::arg("path"))
        .def_prop_ro("info", &PyTiffReader::info, "Size, channels, resolution, layout.")
        .def("read_line", &PyTiffReader::read_line, "The next line, or None after the last one.")
        .def("read", &PyTiffReader::read, "The remaining lines as one ``(lines, width, channels)`` array.")
        .def_prop_ro("lines_read", &PyTiffReader::lines_read, "Lines read so far.")
        .def("__iter__", [](PyTiffReader& self) -> PyTiffReader& { return self; }, nb::rv_policy::reference)
        .def("__next__", &PyTiffReader::next)
        .def("close", &PyTiffReader::close, "Closes the file.")
        .def_prop_ro("closed", &PyTiffReader::closed, "Whether :meth:`close` was called.")
        .def("__enter__", [](PyTiffReader& self) -> PyTiffReader& { return self; }, nb::rv_policy::reference)
        .def("__exit__", [](PyTiffReader& self, const nb::args& /*exc_info*/) { self.close(); });
}

} // namespace scan135py
