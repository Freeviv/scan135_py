#include "io.hpp"

#include <nanobind/stl/filesystem.h>

#include <cerrno>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace scan135py {

namespace {

/** Raises the OSError subclass for @p error (FileNotFoundError, PermissionError, ...). */
[[noreturn]] void raise_os_error(const std::filesystem::path& path, int error)
{
    errno = error != 0 ? error : EIO;
    const nb::object name = nb::cast(path);
    PyErr_SetFromErrnoWithFilenameObject(PyExc_OSError, name.ptr());
    throw nb::python_error();
}

} // namespace

auto checked_u32(std::size_t value, const char* what) -> std::uint32_t
{
    if (value > std::numeric_limits<std::uint32_t>::max()) {
        throw std::length_error(std::string(what) + " too large for a TIFF file");
    }
    return static_cast<std::uint32_t>(value);
}

OutputFile::OutputFile(std::filesystem::path path) : path_(std::move(path))
{
    errno = 0;
    file_.open(path_, std::ios::binary | std::ios::trunc);
    if (!file_) {
        raise_os_error(path_, errno);
    }
}

void OutputFile::close()
{
    errno = 0;
    file_.close();
    if (file_.fail()) {
        raise_os_error(path_, errno);
    }
}

void OutputFile::discard() noexcept
{
    file_.close();
    std::error_code ignored;
    std::filesystem::remove(path_, ignored);
}

InputFile::InputFile(std::filesystem::path path) : path_(std::move(path))
{
    errno = 0;
    file_.open(path_, std::ios::binary);
    if (!file_) {
        raise_os_error(path_, errno);
    }
}

} // namespace scan135py
