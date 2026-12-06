// Shared helpers of the scan135._core extension module.
#ifndef SCAN135_PY_COMMON_HPP
#define SCAN135_PY_COMMON_HPP

#include <nanobind/nanobind.h>
#include <nanobind/ndarray.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace nb = nanobind;

namespace scan135py {

using Samples = std::vector<std::uint16_t>;

/** Any C-contiguous array of uint16 on the CPU, of any shape (numpy, memoryview, ...). */
using InArray = nb::ndarray<const std::uint16_t, nb::c_contig, nb::device::cpu>;
/** One line handed to Python: (pixels, channels). */
using LineArray = nb::ndarray<nb::numpy, std::uint16_t, nb::ndim<2>, nb::c_contig>;
/** A whole image handed to Python: (lines, pixels, channels). */
using ImageArray = nb::ndarray<nb::numpy, std::uint16_t, nb::ndim<3>, nb::c_contig>;

/**
 * Checks an input array's sample count and returns its data, to be read in place.
 *
 * The pointer stays valid as long as @p array (which holds a reference to the
 * Python object) lives, also with the GIL released.
 * @param what Named in the error message, e.g. "line".
 * @param expected Required number of samples.
 */
auto line_data(const InArray& array, std::size_t expected, const char* what) -> const std::uint16_t*;

/** Hands a line to Python without copying it again: (size / channels, channels). Needs the GIL. */
auto to_line_array(Samples&& samples, std::size_t channels) -> LineArray;

/**
 * An image buffer that is filled without the GIL and then handed to Python.
 *
 * Owns the memory until release() gives it to a numpy array.
 */
class ImageBuffer {
public:
    ImageBuffer(std::size_t lines, std::size_t pixels, std::size_t channels);
    ImageBuffer(const ImageBuffer&) = delete;
    auto operator=(const ImageBuffer&) -> ImageBuffer& = delete;
    ImageBuffer(ImageBuffer&& other) noexcept;
    auto operator=(ImageBuffer&& other) noexcept -> ImageBuffer& = delete;
    ~ImageBuffer();

    /** Copies line @p index; throws std::length_error for a wrong size or index. No GIL needed. */
    void set_line(std::size_t index, const Samples& line);
    /** Hands the memory to a numpy array. Needs the GIL; the buffer is empty afterwards. */
    auto release() -> ImageArray;

    [[nodiscard]] auto line_samples() const noexcept -> std::size_t { return pixels_ * channels_; }

private:
    std::uint16_t* data_{};
    std::size_t lines_;
    std::size_t pixels_;
    std::size_t channels_;
};

/**
 * Serialises the calls on one object that release the GIL.
 *
 * Only ever tried, never waited for: concurrent or re-entrant use raises
 * RuntimeError instead of racing or deadlocking.
 */
class Exclusive {
public:
    [[nodiscard]] auto acquire() -> std::unique_lock<std::mutex>
    {
        std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
        if (!lock.owns_lock()) {
            throw std::runtime_error("the object is busy: it is used by another call or thread");
        }
        return lock;
    }

private:
    std::mutex mutex_;
};

/** A timeout given as seconds (int or float) or a datetime.timedelta. */
auto to_milliseconds(nb::handle timeout) -> std::chrono::milliseconds;

/** Raises KeyboardInterrupt etc. (as nb::python_error) if a signal arrived. Takes the GIL itself. */
void check_signals();

/** A std::array as an immutable Python tuple, typed as ``tuple[T, ...]``. */
template <typename T, std::size_t N>
auto to_tuple(const std::array<T, N>& values) -> nb::typed<nb::tuple, T, nb::ellipsis>
{
    nb::list list;
    for (const T& v : values) {
        list.append(v);
    }
    return nb::typed<nb::tuple, T, nb::ellipsis>(nb::tuple(list));
}

void bind_errors(nb::module_& m);
void bind_types(nb::module_& m);
void bind_scanner(nb::module_& m);
void bind_tiff(nb::module_& m);
void bind_image(nb::module_& m);

} // namespace scan135py

#endif // SCAN135_PY_COMMON_HPP
