#!/bin/sh
# trim-icu-data.sh -- remove the ICU data bundle that CCDB never reads.
#
# CCDB reaches ICU only through libpsl's psl_str_to_utf8lower().  That path
# needs root case mapping and the default UTF-8 converter, both compiled into
# libicuuc, and the public-suffix list lives in libpsl.  No ICU data item is
# read, so the whole ~4300-item, ~33 MB bundle is removed and libicudata.a is
# regenerated from an empty archive.
#
# Usage:
#   CC=<compiler> AR=<archiver> trim-icu-data.sh \
#       <icu-tool-dir> <icu-build-srcdir> <vendored-root> <install-libdir> <work-dir> \
#       [<native-icu-tool-dir>]
#
# <icu-tool-dir> is normally <install>/sbin (icupkg, genccode).  Cross builds
# install tools built for the target, which cannot run on the build host; the
# optional <native-icu-tool-dir> (the --with-cross-build ICU's bin dir) is
# preferred when given.  <icu-build-srcdir> is the ICU copy under the build
# tree; the original source/data/in/icudt*.dat is read from there.
# <vendored-root> is used as a fallback when the build tree has been cleaned.
set -eu

tool_dir=${1:?}
build_src=${2:?}
fallback_root=${3:?}
lib_dir=${4:?}
work_dir=${5:?}
native_tool_dir=${6:-}

# CC/AR may contain a launcher prefix such as "ccache /usr/bin/cc", so use
# unquoted expansion on purpose.
cc=${CC:-cc}
ar=${AR:-ar}

mkdir -p "$work_dir"

dat=$(find "$build_src/source/data/in" -maxdepth 1 -name 'icudt*.dat' 2>/dev/null | head -n 1)
if [ -z "$dat" ]; then
    dat=$(find "$fallback_root" -maxdepth 4 -path '*/source/data/in/icudt*.dat' 2>/dev/null | sort | head -n 1)
fi
if [ -z "$dat" ]; then
    echo "trim-icu-data: no icudt*.dat archive found" >&2
    exit 1
fi

# Pick the first tool directory whose icupkg can actually run here.  Target
# musl tools are commonly unloadable on a glibc build host, so the native
# cross-build tools are tried first when configure.sh provided them.
icupkg=
genccode=
try_tool_dir()
{
    [ -n "$1" ] || return 1
    cand=$1
    if [ ! -x "$cand/icupkg" ] && [ -x "$cand/../bin/icupkg" ]; then
        cand="$1/../bin"
    fi
    [ -x "$cand/icupkg" ] && [ -x "$cand/genccode" ] || return 1
    "$cand/icupkg" -l "$dat" > "$work_dir/items.lst" 2> "$work_dir/icupkg.err" || return 1
    icupkg="$cand/icupkg"
    genccode="$cand/genccode"
    return 0
}

if try_tool_dir "$native_tool_dir" || try_tool_dir "$tool_dir"; then
    :
else
    echo "trim-icu-data: no runnable icupkg/genccode (tried '${native_tool_dir:-none}' and '$tool_dir');" \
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
