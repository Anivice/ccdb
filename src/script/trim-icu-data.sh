#!/bin/sh
# trim-icu-data.sh -- shrink ICU's common data archive to the subset CCDB uses.
#
# CCDB reaches ICU only through libpsl's psl_str_to_utf8lower().  That path
# needs root case mapping and the default UTF-8 converter, both compiled into
# libicuuc, and the public-suffix list lives in libpsl.  No ICU data item is
# read, so the whole ~4300-item, ~33 MB bundle is removed and libicudata.a is
# regenerated from an empty archive.
#
# Usage:
#   CC=<compiler> AR=<archiver> trim-icu-data.sh \
#       <icu-tool-dir> <icu-build-srcdir> <vendored-root> <install-libdir> <work-dir>
#
# <icu-tool-dir> is normally <install>/sbin (icupkg, genccode).
# <icu-build-srcdir> is the ICU copy under the build tree; the original
# source/data/in/icudt*.dat is read from there.  <vendored-root> is used as a
# fallback when the build tree has been cleaned.
set -eu

tool_dir=${1:?}
build_src=${2:?}
fallback_root=${3:?}
lib_dir=${4:?}
work_dir=${5:?}

# CC/AR may contain a launcher prefix such as "ccache /usr/bin/cc", so use
# unquoted expansion on purpose.
cc=${CC:-cc}
ar=${AR:-ar}

icupkg="$tool_dir/icupkg"
genccode="$tool_dir/genccode"
if [ ! -x "$icupkg" ] && [ -x "$tool_dir/../bin/icupkg" ]; then
    icupkg="$tool_dir/../bin/icupkg"
fi
if [ ! -x "$genccode" ] && [ -x "$tool_dir/../bin/genccode" ]; then
    genccode="$tool_dir/../bin/genccode"
fi
if [ ! -x "$icupkg" ] || [ ! -x "$genccode" ]; then
    echo "trim-icu-data: icupkg/genccode not found under $tool_dir" >&2
    exit 1
fi

dat=$(find "$build_src/source/data/in" -maxdepth 1 -name 'icudt*.dat' 2>/dev/null | head -n 1)
if [ -z "$dat" ]; then
    dat=$(find "$fallback_root" -maxdepth 4 -path '*/source/data/in/icudt*.dat' 2>/dev/null | sort | head -n 1)
fi
if [ -z "$dat" ]; then
    echo "trim-icu-data: no icudt*.dat archive found" >&2
    exit 1
fi

mkdir -p "$work_dir"
# Cross builds can install target-only ICU tools; leave the data untouched
# rather than failing the build when they cannot run on this host.
if ! "$icupkg" -l "$dat" > "$work_dir/items.lst" 2> "$work_dir/icupkg.err"; then
    echo "trim-icu-data: cannot run $icupkg ($(cat "$work_dir/icupkg.err"));" \
         "leaving the full ICU data in place" >&2
    exit 0
fi

# icudt78l.dat -> icudt78l -> icudt78: ICU's data entry point drops the
# endianness letter from the archive name.
base=$(basename "$dat" .dat)
entry=${base%?}

# Remove every data item.  The runtime path (ucnv_open/u_strToLower/u_strToUTF8
# and psl_builtin) does not read anything from this archive.
"$icupkg" -r "$work_dir/items.lst" "$dat" "$work_dir/$base.dat"
"$genccode" -e "$entry" -f "${base}_dat" -d "$work_dir" "$work_dir/$base.dat"
$cc -O2 -fPIC -I "$lib_dir/../include" -c "$work_dir/${base}_dat.c" -o "$work_dir/${base}_dat.o"
$ar rcs "$lib_dir/libicudata.a" "$work_dir/${base}_dat.o"

echo "trim-icu-data: $dat ($(stat -c %s "$dat") bytes, $(wc -l < "$work_dir/items.lst") items)" \
     "-> $(stat -c %s "$work_dir/$base.dat") bytes (all data removed);" \
     "libicudata.a = $(stat -c %s "$lib_dir/libicudata.a") bytes"
