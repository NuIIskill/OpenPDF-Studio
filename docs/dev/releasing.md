# Releasing

[README](../../README.md) · [Developer documentation](../../README.md#developer-documentation)

Run packaging from the repository root. The scripts create artifacts in
`dist/`; they do not publish a GitHub release. Build and deployment details are
in [Building](building.md) and [Dependencies](dependencies.md).

## Version and documentation

`version.txt` is the central version source. CMake reads it for `APP_VERSION`
and package metadata, and the packaging scripts use it in filenames. It holds
plain numbers, the only form CMake's `project(VERSION)` accepts; the release
stage is named in the README and the [roadmap](../ROADMAP.md). Release
candidates are numbered 0.9.x, because the update check offers no update to a
build that already reports the version of the newest tag.

Before packaging, set the intended version and update the README's version and
installation examples, [Installation](../user/installation.md), and any changed
feature documentation. Keep
[Architecture](architecture.md) aligned when document flows change.

Refresh affected [documentation screenshots](../images/screenshots/README.md)
when the visible interface changes, keeping captions and example sources aligned.

The update checker compares repository tags. A published release tag must
identify the intended source revision and version. Build distributable artifacts
from that revision so their source reference is accurate.

## Translations

Precompiled `.qm` files are embedded through `resources/openpdf-studio.qrc`.
The native build can update the `.ts` sources when Qt LinguistTools is installed:

```bash
cmake --build build --target update_translations
```

Review and translate changed entries in `resources/i18n/`, regenerate the
corresponding `.qm` files with Qt's `lrelease`, and rebuild so the resources
include them. Updating `.ts` files alone does not update the shipped translations.
Check affected screens in both themes and in languages with longer labels.

## Linux RPM, DEB and AppImage

Fetch PDFium and run the package wrapper. The DEB and the AppImage can be built
on any distribution with podman, curl and `file`, the RPM only on Fedora:

```bash
packaging/fetch-pdfium.sh
packaging/linux/package-linux.sh
```

It writes the packages to `dist/`. `BUILD_DIR`, `DIST_DIR`, `JOBS` and
`TOOLS_DIR` override its defaults; `BUILD_TYPE` and additional CMake arguments
apply to the RPM.

The RPM is built natively in `build-pkg/` and links the Qt of the Fedora release
it is built on, so it fits only that release. Its dependencies are derived from
the linked libraries, with PDFium excluded because it is shipped in the package.
Without `rpmbuild` the RPM is skipped.

The DEB and the AppImage are built once, with podman in the container of
`packaging/linux/Containerfile`. It is Ubuntu 24.04, because a program built on
an old system also runs on newer ones but not the other way round. Qt, qpdf and
Tesseract in it are pinned by version and checksum; keep Qt at the version of
the RPM. `package-bundled.sh` runs inside and puts Qt with its plugins into
`usr/lib/openpdf-studio`, where Qt finds them without environment variables.

- The DEB ships what the supported distributions lack or carry in other
  versions. `dpkg-shlibdeps` reads the other dependencies from the packaged files.
- The AppImage also ships every library that is not on every desktop. The list
  of those it leaves out is in `package-bundled.sh`.

Ubuntu 24.04 and Linux Mint 22 are supported until April 2029. After that the
container moves to Ubuntu 26.04.

Before a release, install the DEB in fresh containers of the
[supported distributions](../user/installation.md#linux-packages) and start both
packages on Wayland and X11. Open a file dialog, print and play a video as well;
these load libraries and plugins only at runtime.

## Windows portable ZIP and installer

```bash
packaging/fetch-pdfium.sh
packaging/windows/build-qpdf-mingw.sh
./build-win.sh
packaging/windows/package-win.sh
```

The packaging script uses `build-win/` by default and builds if the executable
is absent. Rebuild explicitly after source or resource changes; an existing
executable is not refreshed by packaging. It stages the executable, DLLs,
plugins, font configuration, OCR data and licenses, then creates:

- `dist/OpenPDF-Studio-<version>-win64-portable.zip`
- `dist/OpenPDF-Studio-<version>-Setup.exe`

Before either is built, `check-imports.py` checks that every import of the
executable, its DLLs and plugins resolves within the staging, and stops the
packaging if one does not.

ZIP creation needs `zip`. The installer uses native `makensis` when available;
otherwise the script downloads the pinned Windows NSIS distribution and runs
it through Wine. `NSIS_CACHE` can override its cache directory.

The portable ZIP carries a writable `config.ini` next to the executable.
That file is removed from staging before the installer is created so an
installed application uses per-user settings. `SOURCE.txt` in the package
records the repository and current commit.

For administrator deployment, the installer accepts `/S` and an optional
`/KEY=…` machine-wide Business License key. See
[Rich media](rich-media.md#where-a-business-license-key-comes-from) for storage
and precedence.

## Validate artifacts and publish

Use the relevant checks in [Testing](testing.md), then install or extract each
package in a clean target environment. Check PDF opening, editing, saved output,
export, OCR, signing and printing as included, plus media playback and conversion
for a full build. Check settings persistence and the portable folder's behavior.
Confirm optional runtime plugins, language data and license texts are present.

![About settings showing the application name and version 0.4.3](../images/screenshots/about-version.png)

*Open Settings → About in the installed artifact and compare its version with
`version.txt`. This reference shows version 0.4.3.*

Include the [license overview](../../LICENSE), the full `LICENSES/` directory
and the notices for shipped dependencies. The official distribution combines
the Core's commercial option with the Business-licensed module; see the
[licensing map](../../LICENSES/README.md).

Publish the verified artifacts and release notes for the intended tag on
[GitHub Releases](https://github.com/NuIIskill/OpenPDF-Studio/releases), and
keep the download page aligned. Note known limitations and the release stage
from the [roadmap](../ROADMAP.md).

After publishing, submit the version to
[winget-pkgs](https://github.com/microsoft/winget-pkgs) as
`nullskill.OpenPDFStudio`, for example with
[Komac](https://github.com/russellbanks/Komac). The manifest names the SHA-256 of
the published `Setup.exe`, so do not replace or delete that file in a release
that winget lists.
