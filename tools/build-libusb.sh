#!/bin/sh
# Builds the libusb that goes into the binary wheels, from the pinned release tarball
# (tools/libusb.env), unmodified. Runs in the manylinux/musllinux containers
# (cibuildwheel before-all); see THIRD_PARTY_NOTICES.md.
#
# --disable-udev: libusb then depends on nothing but libc, so the wheel bundles libusb
# alone, not libudev and its (partly LGPL) dependencies. Device enumeration uses sysfs,
# hotplug uses netlink; scan135 needs neither udev feature.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
. "$here/libusb.env"

work=$(mktemp -d)
cd "$work"
curl -sSfL -o libusb.tar.bz2 "$LIBUSB_URL"
echo "$LIBUSB_SHA256  libusb.tar.bz2" | sha256sum -c -
tar -xjf libusb.tar.bz2
cd "libusb-$LIBUSB_VERSION"

./configure --prefix=/usr/local --libdir=/usr/local/lib --disable-udev --disable-static
make -j"$(nproc)"
make install

# glibc: let the dynamic linker (and so auditwheel) find it; musl searches /usr/local/lib.
if [ -d /etc/ld.so.conf.d ]; then
    echo /usr/local/lib > /etc/ld.so.conf.d/usr-local-lib.conf
    ldconfig
fi
rm -rf "$work"
