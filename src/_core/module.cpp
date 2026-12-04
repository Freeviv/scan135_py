// scan135._core: bindings of the scan135 C++ library's public API.
//
// The package scan135 re-exports everything from here; import that instead.

#include "common.hpp"

NB_MODULE(_core, m)
{
    m.doc() = "Bindings of the scan135 C++ library (Plustek OpticFilm 135i). Import scan135 instead.";

    scan135py::bind_errors(m);
    scan135py::bind_types(m);
    scan135py::bind_tiff(m);  // TiffCompression is a default argument in the scanner binding
    scan135py::bind_image(m);
    scan135py::bind_scanner(m);
}
