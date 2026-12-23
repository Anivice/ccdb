# CCDB

[![CI](https://github.com/Anivice/ccdb/actions/workflows/LinuxBuildAction.yml/badge.svg?branch=main)](https://github.com/Anivice/ccdb/actions/workflows/LinuxStaticBuildAction.yml)  
[![CI](https://github.com/Anivice/ccdb/actions/workflows/LinuxBuildActionAARCH64.yml/badge.svg?branch=main)](https://github.com/Anivice/ccdb/actions/workflows/LinuxStaticBuildAction.yml)  
[![CI](https://github.com/Anivice/ccdb/actions/workflows/LinuxBuildAction_AppImage.yml/badge.svg?branch=main)](https://github.com/Anivice/ccdb/actions/workflows/LinuxStaticBuildAction_AppImage.yml)  
[![CI](https://github.com/Anivice/ccdb/actions/workflows/LinuxBuildActionAARCH64_AppImage.yml/badge.svg?branch=main)](https://github.com/Anivice/ccdb/actions/workflows/LinuxStaticBuildActionAARCH64_AppImage.yml)  
[![CI](https://github.com/Anivice/ccdb/actions/workflows/LinuxBuildAction_MUSL_Static.yml/badge.svg?branch=main)](https://github.com/Anivice/ccdb/actions/workflows/LinuxStaticBuildAction_MUSL_Static.yml)  
[![CI](https://github.com/Anivice/ccdb/actions/workflows/WindowsBuildAction.yml/badge.svg?branch=main)](https://github.com/Anivice/ccdb/actions/workflows/WindowsBuildAction.yml)  

> [!WARNING]
> ***CCDB HAS POOR CHINESE LANGUAGE SUPPORT***
> 
> The translation is incomplete and existing translations are a mess.
> Texts lacking Chinese corresponding translations are shown in English.
> Missing texts will be shown in `~/.cache/ccdb/MISSING-TRANSLATIONS.json` for ***Release Candidates***.

A lightweight terminal dashboard for Clash/Mihomo, written in C++.

![Nload](img/nload.png)

- [Overview](#Overview)
- [Usage](#usage)
- Quick Start Examples:
  * [Example 1: Switch Proxy in a Proxy Group](#example-1-switch-proxy-in-a-proxy-group)
  * [Example 2: Map the Entire Proxy Chain](#example-2-map-the-entire-proxy-chain)
  * [Example 3: Shell Parsing of `get config`](#Example-3-Shell-Parsing-of-get-config)
  * [Example 4: Dump backend debug info](#Example-4-Dump-backend-debug-info)
- [How to Build](#how-to-build)

## Overview

CCDB targets low-resource environments (for example, embedded devices) and users who want a low-overhead dashboard.

CCDB depends on the following open-source libraries:

- [CPP-HTTPLIB v0.72.0](https://github.com/yhirose/cpp-httplib) (Embedded)
- [GNU Readline 8.3](https://ftp.gnu.org/gnu/readline/) (Embedded)
- [GNU Readline 8.2](https://ftp.gnu.org/gnu/readline/)[ for Win32, patch from chrisant996/readline_win32_sample <commit/e0fc03409ace6dd44299d302693c8a6a44e94577>](https://github.com/chrisant996/readline_win32_sample) (Embedded, Windows specific)
- [GNU Ncurses 6.6](https://ftp.gnu.org/gnu/ncurses/) (Embedded)
- [TSL Hopscotch-Hashing Map v2.4.0](https://github.com/Tessil/hopscotch-map) (Embedded)
- [UTF8-CPP 4.2.1](https://github.com/nemtrif/utfcpp) (Embedded)
- [JSON for Modern C++ 3.12.0 <commit/35705d79d878db5ca1a282ec0f8243a80010d24e>](https://github.com/nlohmann/json) (Embedded)
- [Perl 5.42.0](https://www.perl.org/) (Not embedded, required by OpenSSL)
- [OpenSSL 4.1.1](https://github.com/openssl/openssl) (Embedded)
- [GNU Tar 1.35](https://www.gnu.org/software/tar) (Embedded)
- [XXD, from VIM <commit/24bf0b60e901b11a37d877cd5947849c18e1a602>](https://github.com/vim/vim/) (Not embedded, required by the build system)
- [libpsl, 0.23.3](https://github.com/rockdaboot/libpsl/) (Embedded)
- [zlib 1.3.2](https://www.zlib.net/) (Embedded)
- [libpng 1.6.58](https://www.libpng.org/pub/png/libpng.html) (Embedded)
- [stb_image - v2.30 - public domain image loader](http://nothings.org/stb) (Embedded)
- [CImg 4.0.3](https://www.cimg.eu/) (Embedded)
- [libtiv - Original Copyright © 2017-2023, Stefan Haustein, Aaron Liu. Heavily Modified by Anivice](https://github.com/stefanhaustein/TerminalImageViewer) (Embedded)
- [Abseil - C++ Common Libraries 20260817.0](https://github.com/abseil/abseil-cpp/) (Embedded, required by RE2)
- [RE2, a regular expression library 2025-11-05 <commit/2da0056814cf180480a19f5cf811e7e1c054bf6d>](https://github.com/google/re2) (Embedded)
- [C++ Cache implementation v0.1.1](https://github.com/vpetrigo/caches) (Embedded)
- [ICU, International Components for Unicode 78.3](https://github.com/unicode-org/icu) (Embedded)
- [SRELL 2026.07 (17 September 2026), BSD-2-Clause.](https://akenotsuki.pages.dev/misc/srell/releases/srell2026_07.zip) (Embedded)

> ALL SOURCES ARE VENDORED WITH NO ADDITIONAL DOWNLOAD AT COMPILE TIME.

### Direct Downloads:

#### Linux

##### 1. Define get function.

```bash
# Bash:
ccdb_get() {
    local prefix="$1" asset="$2" output="${3:-$2}"
    local page json line tag sha

    for ((page=1; ;page++)); do
        json=$(curl -fsSL \
          "https://api.github.com/repos/Anivice/ccdb/releases?per_page=100&page=$page") || return 1

        [[ "$json" == "[]" ]] && break

        while IFS= read -r line; do
            [[ $line =~ \"tag_name\"[[:space:]]*:[[:space:]]*\"([^\"]+)\" ]] || continue

            tag="${BASH_REMATCH[1]}"
            [[ "$tag" == "$prefix".* ]] || continue

            sha="${tag#"$prefix".}"
            [[ "$sha" =~ ^[0-9a-f]{8}$ ]] || continue

            if curl -fLSs --retry 3 \
                -o "$output" \
                "https://github.com/Anivice/ccdb/releases/download/$tag/$asset"; then
                printf 'Downloaded %s (%s)\n' "$output" "$tag"
                return 0
            fi
        done <<< "$json"
    done

    printf 'No matching release asset: %s / %s\n' "$prefix" "$asset" >&2
    return 1
}
```

##### 2. Get assets.

- Linux x86_64, musl-static:  
  
  ```bash
  ccdb_get ccdb.NightlyBuild_x86_64_static ccdb
  ```
- Linux i586, musl-static:  
  
  ```bash
  ccdb_get ccdb.NightlyBuild_i586_static ccdb
  ```
- Linux ARMv7 hard-float, musl-static:  
  
  ```bash
  ccdb_get ccdb.NightlyBuild_armv7hf_static ccdb
  ```
- Linux AArch64, musl-static:  
  
  ```bash
  ccdb_get ccdb.NightlyBuild_aarch64_static ccdb
  ```
- Linux x86_64, dynamically linked:  
  
  ```bash
  ccdb_get ccdb.NightlyBuild ccdb && ccdb_get ccdb.NightlyBuild libccdb.so
  ```
- Linux AArch64, dynamically linked:  
  
  ```bash
  ccdb_get ccdb.NightlyBuild.aarch64 ccdb && ccdb_get ccdb.NightlyBuild.aarch64 libccdb.so
  ```
- Linux x86_64, AppImage:  
  
  ```bash
  ccdb_get ccdb.NightlyBuild.AppImage ccdb ccdb.AppImage
  ```
- Linux AArch64, AppImage:  
  
  ```bash
  ccdb_get ccdb.NightlyBuild.AppImage.aarch64 ccdb ccdb.AppImage
  ```

#### Windows

```powershell
function Get-CCDB {
    param(
        [string]$Prefix,
        [string]$Asset = "ccdb.exe",
        [string]$Output = $Asset
    )

    $pattern = '^' + [regex]::Escape($Prefix) + '\.[0-9a-f]{8}$'

    for ($page = 1; ; $page++) {
        $uri = "https://api.github.com/repos/Anivice/ccdb/releases?per_page=100&page=$page"

        $json = (& curl.exe -fsSL $uri) -join "`n"
        if ($LASTEXITCODE -ne 0) {
            throw "GitHub API request failed."
        }

        if ($json.Trim() -eq '[]') { break }

        foreach ($release in ($json | ConvertFrom-Json)) {
            if ($release.draft -or -not $release.prerelease) {
                continue
            }

            if ($release.tag_name -cnotmatch $pattern) {
                continue
            }

            $item = $release.assets |
                Where-Object {
                    $_.name -ceq $Asset -and
                    $_.state -eq "uploaded"
                } |
                Select-Object -First 1

            if ($null -eq $item) { continue }

            & curl.exe -fL --retry 3 `
                -o $Output `
                $item.browser_download_url

            if ($LASTEXITCODE -eq 0) {
                Write-Host "Downloaded $Output ($($release.tag_name))"
                return
            }
        }
    }

    throw "No matching release asset: $Prefix / $Asset"
}
```

##### 2. Get assets.

```powershell
Get-CCDB ccdb.NightlyBuild.windows.x64 ccdb.exe
```

## Usage

Use `help` command to see usage details.

Right-click a live table row to focus it. In `get log` this also copies the
message without its timestamp or level. In `get connections` it copies the
connection details as JSON.

In a live table, press `/` to edit the search or command line. Click to move the
cursor and drag to select text. Typing or pasting replaces the selection.
Backspace and Delete remove it. Right-click a selection to copy and clear the
selection, or right-click without a selection to paste at the cursor.

Ctrl+Shift+C (`Copy = ^[[99;6u`) copies the selection and keeps it selected.
With no selection it does nothing. While editing on POSIX, Ctrl+C also copies
by default because some terminals send the same byte for both shortcuts.
Leaving the editor restores the previous terminal signal setting.
Ctrl+Shift+V (`Paste = ^[[118;6u`) pastes
at the cursor or replaces the selection. To bind Insert to paste instead, set
`Paste = ^[[2~` under `[Shortcut]` in `~/.ccdbrc`. Your terminal's own paste
shortcut works independently. Bracketed paste converts line breaks and tabs
to spaces so a paste cannot submit a command.

ccdb sends OSC 52 clipboard requests on every platform. On Linux it also
tries Wayland (`wl-copy` and `wl-paste` from `wl-clipboard`) and X11
(`xclip` and `xsel`). These utilities are optional. Copy sends the text to
all available destinations. Paste uses the first valid, nonempty text
response. Transfers are limited to 100,000 UTF-8 bytes.

Over SSH or in a container, OSC 52 targets the terminal's clipboard if
permitted. Linux utilities can also access any graphical session reachable
from the process, which may have a different clipboard. The terminal's own
paste shortcut remains available if clipboard reads fail.

Press Tab twice to list candidates in a command,
this will list all the available candidates like proxy endpoints or groups,
with additional information like latency (if tested) and vector index.

To run a shell command, prefix it with `"$ "` (dollar sign + space/`$[WITH A SPACE]`).

> **NOTE 1:**
> 
> Double tab will show the helper details of each and every candidate:
> 
> ![img](img/helper.png)
> ![img](img/helper2.png)

> **NOTE 2:**
> 
> https://github.com/Anivice/ccdb/blob/c5b70b0a5202ae794469e36ee95c3f00c646facf/ccdbrc.example#L56-L57
> 
> Comments for the aliases will be noted and printed in the double tab helper as well:
> 
> e.g.:
> 
> ~/.ccdbrc definition: ![~/.ccdbrc definition](img/helper4.png)
> 
> Helper output: ![Helper output](img/helper3.png)

### Example 1: Switch Proxy in a Proxy Group

#### Step 1

Select the group you want to switch by the following command:

```bash
set vgroup [DOUBLE TAB TO LIST GROUPS YOU WANT TO SWITCH]
```

You should see the vector results similar to this image (groups and endpoints are redacted):

![Image](img/set_vgroup.png)

#### Step 2

Say, I want to change group `44`.
Use the following command to list the proxy I can set for this group:

```bash
set vgroup 44 [DOUBLE TAB TO LIST WHICH PROXY ENDPOINT YOU WANT TO SWITCH TO]
```

![Image](img/set_vgroup2.png)

> As is shown in the above image, currently selected proxy is marked with a prefix " * "
> and is highlighted in the candidate selection prompt.
> The selected endpoint for the above proxy group `44` is `3`.

#### Additional Note

If you tested latency before using `get latency`,
the latency results will be shown in the parentheses, i.e., `([\d]+)`,
as is shown in the following image.

![Image](img/set_vgroup3.png)

### Example 2: Map the Entire Proxy Chain

![Image](img/mapProxyChains.png)

### Example 3: Shell Parsing of `get config`

CCDB supports shell parsing of its own command outputs.
This can be useful for commands like `get config` to parse JSON on external utilities like `jq`.
For example, you can select `dns-hijack` from the JSON reply from backend using 
`get config | jq -r '.tun["dns-hijack"]'`:

![Image](img/ccdb_get_config_jq.png)

Or, you can even pipe a POSIX script into the pipeline:

![Image](img/script_pipe.png)

As you can see, when executing a piped script, you can invoke `ccdb` with
environment variable `$CCDB`, which is a duplicate of the parent `ccdb` arguments.

### Example 4: Dump backend debug info

```bash
   ccdb> get memory pprof heap > /tmp/heap
```

Here we dumped backend heap file to `/tmp/heap`.

## How to Build

### Linux

#### Requirements

You need

* a complete C++ toolchain of either GCC or Clang that can process at least C++ 17 (GCC >= 13 would be fine)
* `cmake` and your build system of choice (either Unix Makefile [`make`] or Ninja [`ninja`]).
* `tar`, `sed`, and `grep`, the standard POSIX tools that should exist on all Linux systems by default.
* GNU's `automake`, required by `tar` package for `ccdb`

to build CCDB.

All dependencies are embedded inside the source code. No additional installation required.

#### CMake Settings

* `OPENSSL_TARGET`: Supported openssl target, if you are cross-compiling you need to specify a platform.
* `OPENSSL_LIBP`: Depending on the target, openssl can have its lib in `.../lib` or `.../lib64`, you can tell CMake this info by setting it to `lib` or `lib64`.

#### Build

##### Linux

On x86_64, you can use the command

```bash
  git clone https://github.com/Anivice/ccdb --depth=1 && \
  cd ccdb && mkdir build && cd build && \
  cmake ../src/ -DPERL_MAKE_ADDITIONAL_FLAGS=-j$(nproc) -DOPENSSL_MAKE_ADDITIONAL_FLAGS=-j$(nproc) -DREADLINE_MAKE_ADDITIONAL_FLAGS=-j$(nproc) -DNCURSES_MAKE_ADDITIONAL_FLAGS=-j$(nproc) \
      -DCC_ADDITIONAL_OPTIONS="-O3 -fomit-frame-pointer -ffast-math -fstrict-aliasing -fdata-sections -ffunction-sections -D_FORTIFY_SOURCE=2 -fno-stack-protector -s" \
      -DLD_ADDITIONAL_OPTIONS="-O3 -fomit-frame-pointer -ffast-math -fstrict-aliasing -fdata-sections -ffunction-sections -D_FORTIFY_SOURCE=2 -fno-stack-protector -s" \
      -DOPENSSL_TARGET=linux-x86_64 -DOPENSSL_LIBP=lib64 && \
  make -j$(nproc)
```

to build locally.

##### Windows

```powershell
git clone https://github.com/Anivice/ccdb --depth=1
cd ccdb
New-Item -ItemType Directory -Force -Path build | Out-Null
cd build

# Set this to the CMake on your own machine
$cmake = "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"

& $cmake ../src/
& $cmake --build . --config Release --parallel 32
```

# Disclaimers

***THIS PROJECT INCORPORATES THE USE OF ARTIFICIAL INTELLIGENCE.***

**This is free software; 
There is *NO* warranty;
not even for MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
This project is provided "as is." DO NOT use it in production.**

**The author is *not* responsible for any data losses, credential leaks,
or other possible damages done to your work or machine due to even
the correct and simple use of the tool.**

## **YOU HAVE BEEN WARNED**

---

**CCDB is GPLv3-licensed to comply with its statically linked GPL dependencies.**

See `LICENSE` for details.
