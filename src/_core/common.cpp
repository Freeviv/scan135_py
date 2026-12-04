#include "common.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace scan135py {

auto to_samples(const InArray& array, std::size_t expected, const char* what) -> Samples
{
    const std::size_t size = array.size();
    if (expected != 0 && size != expected) {
        throw nb::value_error((std::string(what) + " has " + std::to_string(size) + " samples, expected " +
                               std::to_string(expected))
                                  .c_str());
    }
    const std::uint16_t* first = array.data();
    return size == 0 ? Samples{} : Samples(first, first + size);
}

auto to_line_array(Samples&& samples, std::size_t channels) -> LineArray
{
    auto* owned = new Samples(std::move(samples));
    nb::capsule owner(owned, [](void* p) noexcept { delete static_cast<Samples*>(p); });
    return LineArray(owned->data(), {owned->size() / channels, channels}, owner);
}

ImageBuffer::ImageBuffer(std::size_t lines, std::size_t pixels, std::size_t channels)
    : lines_(lines), pixels_(pixels), channels_(channels)
{
    constexpr std::size_t kMax = std::numeric_limits<std::size_t>::max() / sizeof(std::uint16_t);
    if (pixels != 0 && channels != 0 && lines > kMax / pixels / channels) {
        throw std::length_error("image too large");
    }
    data_ = new std::uint16_t[std::max<std::size_t>(lines * pixels * channels, 1)];
}

ImageBuffer::ImageBuffer(ImageBuffer&& other) noexcept
    : data_(std::exchange(other.data_, nullptr)), lines_(other.lines_), pixels_(other.pixels_),
      channels_(other.channels_)
{
}

ImageBuffer::~ImageBuffer() { delete[] data_; }

void ImageBuffer::set_line(std::size_t index, const Samples& line)
{
    if (index >= lines_ || line.size() != line_samples()) {
        throw std::length_error("line " + std::to_string(index) + " does not fit the image");
    }
    std::copy(line.begin(), line.end(), data_ + index * line_samples());
}

auto ImageBuffer::release() -> ImageArray
{
    std::uint16_t* data = std::exchange(data_, nullptr);
    nb::capsule owner(data, [](void* p) noexcept { delete[] static_cast<std::uint16_t*>(p); });
    return ImageArray(data, {lines_, pixels_, channels_}, owner);
}

auto to_milliseconds(nb::handle timeout) -> std::chrono::milliseconds
{
    double seconds = 0.0;
    try {
        seconds = nb::hasattr(timeout, "total_seconds") ? nb::cast<double>(timeout.attr("total_seconds")())
                                                        : nb::cast<double>(timeout);
    }
    catch (const nb::cast_error&) {
        throw nb::type_error("a timeout is a number of seconds or a datetime.timedelta");
    }
    if (!std::isfinite(seconds) || seconds < 0.0) {
        throw nb::value_error("a timeout must be finite and not negative");
    }
    constexpr double kMaxSeconds = 1e9; // about 31 years
    if (seconds > kMaxSeconds) {
        throw nb::value_error("timeout too large");
    }
    return std::chrono::ceil<std::chrono::milliseconds>(std::chrono::duration<double>(seconds));
}

void check_signals()
{
    nb::gil_scoped_acquire gil;
    if (PyErr_CheckSignals() != 0) {
        throw nb::python_error();
    }
}

} // namespace scan135py
