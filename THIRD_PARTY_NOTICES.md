# Third-party software in the scan135 binary wheels

The Python bindings themselves are under the MIT license (`LICENSE`). The binary wheels
(`scan135-*.whl`) also contain the following software. The full license texts are in
`LICENSES/`, which is installed with the package under `scan135-<version>.dist-info/licenses/`.
The source distribution (`scan135-*.tar.gz`) contains none of it; it fetches or uses
these components at build time.

## libusb 1.0.30: GNU Lesser General Public License 2.1 or later

The wheels contain libusb, unmodified, as a separate shared library:
`scan135.libs/libusb-1-<hash>.0.so.0.6.0` in `site-packages`, loaded by
`scan135/_core*.so` at import time. Copyright © 2001 Johannes Erdfelt, © 2007-2009 Daniel
Drake, © 2010-2012 Peter Stuge, © 2008-2016 Nathan Hjelm and the other libusb authors
(`AUTHORS` in the libusb source). License: `LICENSES/LGPL-2.1-or-later.txt`.

**Source code.** Each GitHub release of scan135 that has wheels attached also has the exact
libusb source they were built from, `libusb-1.0.30.tar.bz2`, attached
(<https://github.com/Freeviv/scan135_py/releases>). It is the unmodified upstream release
tarball (<https://github.com/libusb/libusb/releases/tag/v1.0.30>), SHA-256
`fea36f34f9156400209595e300840767ab1a385ede1dc7ee893015aea9c6dbaf`.

**How it was built.** `tools/build-libusb.sh` in the scan135 source, at the release tag:

```sh
./configure --prefix=/usr/local --libdir=/usr/local/lib --disable-udev --disable-static
make && make install
```

in the manylinux_2_28 / musllinux_1_2 build containers. `auditwheel repair` then copies the
library into the wheel, gives it a unique file name and points `_core` at that name.

**Using a modified libusb.** `_core` links libusb dynamically, so you can replace it:

- build your libusb version (interface-compatible with 1.0.30) and copy its
  `libusb-1.0.so.0` over `site-packages/scan135.libs/libusb-1-<hash>.0.so.0.6.0`,
  keeping that file name; or
- install scan135 from source (`pip install scan135-<version>.tar.gz`, the sdist attached
  to the same release, or `pip install .` in a checkout), which links the libusb installed
  on your system.

## nanobind: BSD 3-Clause

Compiled into `scan135/_core*.so`. Copyright © 2022 Wenzel Jakob. License:
`LICENSES/nanobind-BSD-3-Clause.txt`. Source: <https://github.com/wjakob/nanobind>.

nanobind includes **robin_map** (MIT), copyright © 2017 Thibaut Goetghebuer-Planchon.
License: `LICENSES/robin-map-MIT.txt`. Source: <https://github.com/Tessil/robin-map>.

## scan135 C++ library: MIT

Compiled into `scan135/_core*.so`. Copyright © 2026 Jan Schoneberg. License:
`LICENSES/scan135-MIT.txt`. Source: <https://github.com/Freeviv/scan135>, at the commit
`SCAN135_PY_GIT_TAG` in `CMakeLists.txt`.
