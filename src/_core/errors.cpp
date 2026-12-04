// Translation of the library's exceptions (scan135/error.hpp) into the Python
// classes of scan135._errors, which carry the extra attributes (code, line).
//
// The classes are looked up when an exception is translated, not at import, so
// that _core can be imported on its own (the stub generator does that).

#include "common.hpp"

#include "scan135/error.hpp"

#include <exception>

namespace scan135py {

namespace {

void raise(const char* name, const nb::tuple& args)
{
    const nb::object cls = nb::module_::import_("scan135._errors").attr(name);
    const nb::object instance = nb::steal(PyObject_CallObject(cls.ptr(), args.ptr()));
    if (!instance.is_valid()) {
        throw nb::python_error();
    }
    PyErr_SetObject(cls.ptr(), instance.ptr());
}

void translate(const std::exception_ptr& error, void* /*payload*/)
{
    try {
        std::rethrow_exception(error);
    }
    catch (const scan135::UsbError& e) {
        raise("UsbError", nb::make_tuple(e.what(), e.code()));
    }
    catch (const scan135::ConfigError& e) {
        raise("ConfigError", nb::make_tuple(e.what(), e.line()));
    }
    catch (const scan135::ProtocolError& e) {
        raise("ProtocolError", nb::make_tuple(e.what()));
    }
    catch (const scan135::FileFormatError& e) {
        raise("FileFormatError", nb::make_tuple(e.what()));
    }
    catch (const scan135::Error& e) {
        raise("Error", nb::make_tuple(e.what()));
    }
}

} // namespace

void bind_errors(nb::module_& /*m*/) { nb::register_exception_translator(translate); }

} // namespace scan135py
