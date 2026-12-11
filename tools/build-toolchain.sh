#!/bin/sh
# Build a pdp11-aout cross toolchain (binutils + C-only GCC) in toolchain/.
# Run by hand: `make` never invokes this.  Downloads roughly 130 MB from
# $MIRROR, verifies GNU signatures, compiles.  No root needed.
set -eu
BINUTILS=2.45.1
GCC=14.3.0
MIRROR=${MIRROR:-https://ftp.gnu.org/gnu}
TOP=$(cd "$(dirname "$0")/.." && pwd)
PREFIX=$TOP/toolchain
WORK=$TOP/toolchain-build
JOBS=${JOBS:-$(nproc)}

command -v gpgv >/dev/null || { echo "gpgv is required to verify downloads" >&2; exit 1; }
mkdir -p "$WORK/dl" "$WORK/src" "$WORK/b-binutils" "$WORK/b-gcc"
cd "$WORK/dl"
fetch() { [ -f "$2" ] || { curl -fL -o "$2.part" "$1/$2"; mv "$2.part" "$2"; }; }
fetch "$MIRROR" gnu-keyring.gpg
for p in "binutils binutils-$BINUTILS" "gcc/gcc-$GCC gcc-$GCC"; do
	set -- $p
	fetch "$MIRROR/$1" "$2.tar.xz"
	fetch "$MIRROR/$1" "$2.tar.xz.sig"
	gpgv --keyring ./gnu-keyring.gpg "$2.tar.xz.sig" "$2.tar.xz"
	[ -d "../src/$2" ] || tar xf "$2.tar.xz" -C ../src
done
# GCC miscompiles long comparisons, 32-bit multiply, some right shifts and
# long loads through their own destination, and LRA can address a spill slot at
# the wrong stack offset around a call.  A tree with an older version of
# the patch is replaced.
PATCH=$TOP/tools/patches/gcc-$GCC-pdp11-codegen.patch
STAMP=$WORK/src/gcc-$GCC/.codegen-patched
if ! cmp -s "$PATCH" "$STAMP"; then
	if [ -f "$STAMP" ]; then
		rm -rf "$WORK/src/gcc-$GCC"
		tar xf "$WORK/dl/gcc-$GCC.tar.xz" -C "$WORK/src"
	fi
	patch -d "$WORK/src/gcc-$GCC" -p1 < "$PATCH"
	cp "$PATCH" "$STAMP"
fi
# libgcc's own floating point (fp-bit.c) does not work with the PDP-11's F and
# D formats: put tools/libgcc/decfp.c in its place.  Safe to repeat.
CONF=$WORK/src/gcc-$GCC/libgcc/config
cp "$TOP/tools/libgcc/decfp.c" "$CONF/pdp11/decfp.c"
sed -i 's|pdp11/t-pdp11 t-fdpbit|pdp11/t-pdp11|' "$WORK/src/gcc-$GCC/libgcc/config.host"
grep -q decfp.c "$CONF/pdp11/t-pdp11" ||
	printf '\nLIB2ADD += $(srcdir)/config/pdp11/decfp.c\n' >> "$CONF/pdp11/t-pdp11"
# GMP/MPFR/MPC in-tree; this GCC script checks its own checksums.
(cd "$WORK/src/gcc-$GCC" && ./contrib/download_prerequisites)

cd "$WORK/b-binutils"
../src/binutils-$BINUTILS/configure --target=pdp11-aout --prefix="$PREFIX" \
	--disable-nls --disable-werror --disable-gdb --disable-gprofng
make -j"$JOBS" MAKEINFO=true
make install MAKEINFO=true

PATH=$PREFIX/bin:$PATH; export PATH
cd "$WORK/b-gcc"
../src/gcc-$GCC/configure --target=pdp11-aout --prefix="$PREFIX" \
	--enable-languages=c --without-headers --disable-nls --disable-libssp \
	--disable-shared --disable-threads --disable-bootstrap
rm -rf pdp11-aout/libgcc pdp11-aout/msoft-float/libgcc	# rebuild with the current compiler
make -j"$JOBS" all-gcc all-target-libgcc MAKEINFO=true
make install-gcc install-target-libgcc MAKEINFO=true
echo "toolchain installed in $PREFIX"
