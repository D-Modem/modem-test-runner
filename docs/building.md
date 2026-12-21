# Building modem-test-runner

modem-test-runner is C++17 with no dependencies. It uses only the
standard library, the POSIX API or the Win32 API, and Winsock 2.

## Linux, macOS and the BSDs

    cmake -B build
    cmake --build build
    ctest --test-dir build

The program is `build/mtr`.

You can also use `make`. The `Makefile` only calls CMake:

    make                       # cmake -B build, then cmake --build build
    make <target>...           # build only these targets
    make test                  # build, then run the tests (ctest)
    sudo make install          # cmake --install build
    sudo make install <name>   # install only this component (make components)

For a cross build, give the settings to `make`. For example:
`make BUILD_DIR=build-win TOOLCHAIN=cmake/clang-retro.cmake CMAKE_ARGS="-DCLANG_RETRO_CONFIG=win98"`.
The comments at the top of the `Makefile` tell about all settings.

## Windows, with clang-retro

Use the toolchain of [clang-retro](https://github.com/clang-retro/toolchain).
D-Modem uses the same toolchain for its Windows builds.

1. Get the toolchain package (in a checkout of `clang-retro/toolchain`):

       packaging/get-toolchain.sh /opt/clang-retro

2. Configure and build for one target:

       cmake -B build-win -G Ninja \
           -DCMAKE_TOOLCHAIN_FILE=cmake/clang-retro.cmake \
           -DCLANG_RETRO_CONFIG=win98
       cmake --build build-win

   The program is `build-win/mtr.exe`. It is one file. It needs only
   the DLLs of Windows.

| `CLANG_RETRO_CONFIG` | Oldest Windows | DLLs |
|---|---|---|
| `win32-picolibc` | Windows 95 and NT 4.0 | `KERNEL32.dll`, `WS2_32.dll` |
| `win98` | Windows 98 and NT 4.0 | `KERNEL32.dll`, `msvcrt.dll`, `WS2_32.dll` |
| `winxp` | Windows XP | `KERNEL32.dll`, `msvcrt.dll`, `WS2_32.dll` |
| `win7-x64` | Windows 7, 64 bit | `KERNEL32.dll`, `msvcrt.dll`, `WS2_32.dll` |

Windows 95 needs the Winsock 2 update (`WS2_32.dll`). Windows 98 and later
have it.

If Wine is installed, CMake runs the Windows tests in Wine:
`ctest --test-dir build-win`.

### mtr-gui (the GUI)

`mtr-gui.exe` (refer to [gui.md](gui.md)) also needs the MFC of
clang-retro ([clang-retro/mfc](https://github.com/clang-retro/mfc)). The
CI uses the commit in `MFC_COMMIT` of `.github/workflows/ci.yml`.

1. Build the static MFC libraries for the target:

       git clone https://github.com/clang-retro/mfc
       make -C mfc BIN=/opt/clang-retro/bin \
           CFG=/opt/clang-retro/bin/win98.cfg static

   The libraries go into `mfc/build/win98`.

2. Configure with `MTR_GUI` and `MFC_DIR`, and build:

       cmake -B build-win -G Ninja \
           -DCMAKE_TOOLCHAIN_FILE=cmake/clang-retro.cmake \
           -DCLANG_RETRO_CONFIG=win98 \
           -DMTR_GUI=ON -DMFC_DIR=$PWD/mfc
       cmake --build build-win

   The program is `build-win/mtr-gui.exe`.

Use the targets `win98`, `winxp` or `win7-x64`. The CI does not build
`mtr-gui` for `win32-picolibc`.

## The tests

`mtr_tests` has these tests:

- The JSON code, the test data stream and the parser of the CONNECT
  reports.
- The whole harness (`mtr run` and `mtr agent`) on two fake modems. The
  fake modems are on TCP ports. They call each other, send the data of a
  call to each other, and obey `+++` and `ATH`.

`mtr_usage` runs `mtr run --list` with the built-in matrix.

## The built-in files

CMake puts `data/profiles.json` and `data/matrix.json` into the program.
Thus, `mtr` needs no other files. `mtr defaults <folder>` writes the two
files, so that you can change them and give them with `--profiles` and
`--matrix`.
