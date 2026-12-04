// Files for the TIFF reader and writer, with Python's error reporting (OSError and subclasses).
#ifndef SCAN135_PY_IO_HPP
#define SCAN135_PY_IO_HPP

#include "common.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>

namespace scan135py {

/** A size as uint32, for TIFF fields; std::length_error (ValueError) if it does not fit. */
auto checked_u32(std::size_t value, const char* what) -> std::uint32_t;

/** A binary output file. Construct and close() with the GIL held: failures raise OSError. */
class OutputFile {
public:
    explicit OutputFile(std::filesystem::path path);
    OutputFile(const OutputFile&) = delete;
    auto operator=(const OutputFile&) -> OutputFile& = delete;
    ~OutputFile() = default;

    [[nodiscard]] auto stream() noexcept -> std::ofstream& { return file_; }
    [[nodiscard]] auto path() const noexcept -> const std::filesystem::path& { return path_; }
    [[nodiscard]] auto is_open() const noexcept -> bool { return file_.is_open(); }

    /** Flushes and closes; OSError if that fails. */
    void close();
    /** Closes and deletes the file, ignoring errors. */
    void discard() noexcept;

private:
    std::filesystem::path path_;
    std::ofstream file_;
};

/** A binary input file. Construct with the GIL held: failures raise OSError. */
class InputFile {
public:
    explicit InputFile(std::filesystem::path path);

    [[nodiscard]] auto stream() noexcept -> std::ifstream& { return file_; }
    void close() noexcept { file_.close(); }

private:
    std::filesystem::path path_;
    std::ifstream file_;
};

} // namespace scan135py

#endif // SCAN135_PY_IO_HPP
