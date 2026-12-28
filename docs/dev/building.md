# Building

[README](../../README.md) · [Developer documentation](../../README.md#developer-documentation)

Build requirements are CMake 3.20 or later, a C++20 compiler and Qt 6.12 Core,
Widgets, Gui and Network; Qt 6.10 is too old. Optional libraries and the
features they enable are listed in [Dependencies](dependencies.md).

## Linux

Install the development packages of your distribution first.

Fedora 45 has everything:

```bash
sudo dnf install gcc-c++ cmake qt6-qtbase-devel qt6-qtmultimedia-devel \
                 qt6-qttools-devel qt6-qtimageformats qpdf-devel gnutls-devel \
                 p11-kit-devel tesseract-devel zlib-devel
```

Ubuntu 26.04 and Debian 13 ship an older Qt. Install Qt 6.12 with Qt Multimedia
and Qt Image Formats through the [Qt installer](https://www.qt.io/download-open-source),
and the rest with apt:

```bash
sudo apt install build-essential cmake curl pkg-config libgl-dev libegl-dev \
                 libqpdf-dev libgnutls28-dev libp11-kit-dev libtesseract-dev \
                 zlib1g-dev libva2 libva-drm2 libva-x11-2 libxcb-cursor0
```

On Debian 13 also install `clang`, because its GCC 14 stops with an internal
error in the Qt headers.

On Ubuntu 24.04 qpdf is too old as well. Build the DEB and the AppImage in the
container instead, see [Releasing](releasing.md#linux-rpm-deb-and-appimage).

Then fetch the source and build:

```bash
git clone https://github.com/NuIIskill/OpenPDF-Studio.git
cd OpenPDF-Studio
packaging/fetch-pdfium.sh
./build.sh
./build/OpenPDFStudio
```

With Qt from the installer, name its directory:

```bash
./build.sh -DCMAKE_PREFIX_PATH="$HOME/Qt/6.12.1/gcc_64"
# Debian 13:
CC=clang CXX=clang++ ./build.sh -DCMAKE_PREFIX_PATH="$HOME/Qt/6.12.1/gcc_64"
```

The PDFium fetch script downloads the pinned Linux and Windows x86_64
libraries into `third_party/pdfium/` and verifies their checksums. It requires
curl, tar and sha256sum. PDFium is required: configuring stops without it.

`build.sh` configures and builds Release by default, producing
`build/OpenPDFStudio`. It accepts these environment variables:

| Variable | Default | Purpose |
| --- | --- | --- |
| `BUILD_DIR` | `build` | Build directory |
| `BUILD_TYPE` | `Release` | CMake build type |
| `JOBS` | `nproc` | Parallel build jobs |

Other arguments are passed to CMake. For example:

```bash
BUILD_DIR=build-debug BUILD_TYPE=Debug JOBS=4 ./build.sh -DOPENPDF_RICH_MEDIA=OFF
```

Equivalent direct CMake commands:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

The native Linux binary uses Wayland and falls back to X11 unless
`QT_QPA_PLATFORM` is already set. A graphical launch needs the corresponding
Qt platform plugin. For headless checks, see [Testing](testing.md).

## Configure features

Optional dependencies are detected during configuration; read its output to
confirm qpdf, OCR, digital signatures, document import and media.
Feature defines such as `HAVE_QPDF` are set by CMake detection, not by
passing them manually to the compiler.

- `-DPDFium_DIR=/path/to/pdfium` selects a directory containing
  `PDFiumConfig.cmake`. The default is `third_party/pdfium/linux-x64` on
  Linux and `third_party/pdfium/win-x64` on Windows.
- `-DOPENPDF_RICH_MEDIA=OFF` builds the Core without the media module. A
  checkout with the module directory absent also configures and builds.
- `-Dqpdf_DIR=/path/to/lib/cmake/qpdf` selects a qpdf CMake package when needed.

If qpdf or, on Linux, Qt Multimedia is missing, CMake warns and skips the whole
Rich Media module. Other optional features are likewise compiled according
to the libraries found. See [Dependencies](dependencies.md) for detection details.

## Windows cross-build

The repository provides a Linux-to-Windows x86_64 build using MinGW-w64 and
Qt 6 for Windows. On Fedora, the build script documents these toolchain packages:

```bash
sudo dnf install mingw64-filesystem mingw64-qt6-qtbase mingw64-qt6-qtsvg \
                 mingw64-qt6-qtimageformats
```

Then fetch PDFium, build qpdf for MinGW and build the application:

```bash
packaging/fetch-pdfium.sh
packaging/windows/build-qpdf-mingw.sh
./build-win.sh
```

qpdf goes into `third_party/mingw64/`; the executable and deployed runtime
files go into `build-win/`. Qt Multimedia is not required on Windows; the
media module uses DirectShow and MFPlay. Digital signing uses the Windows
certificate store through CNG.

OCR needs `mingw64-tesseract`. The build deploys German, English and French
language data from the host's `tesseract-langpack-deu`, `-eng` and `-fra`
packages. `TESSDATA_SRC` can override the default
`/usr/share/tesseract/tessdata` source directory. TIFF and WebP need
`mingw64-qt6-qtimageformats`.

`build-win.sh` accepts `BUILD_DIR`, `BUILD_TYPE`, `JOBS` and additional CMake
arguments. It detects a system MinGW/Qt toolchain; use
`TOOLCHAIN_FILE=/path/to/toolchain.cmake` to override it. Dependency deployment
uses the Fedora MinGW sysroot paths in the script, so another toolchain may
need deployment adjustments. Host pkg-config is deliberately excluded during
cross-compilation to avoid mixing Linux and Windows headers.

## Packages and translations

Use [Releasing](releasing.md) for RPM, DEB, AppImage, Windows ZIP and installer
creation, plus translation updates. For build failures or missing runtime
features, see [Troubleshooting](../user/troubleshooting.md).
