# Installation

[README](../../README.md) · [User documentation](../../README.md#user-documentation)

Packages are provided for Linux x86_64 and Windows x86_64, and a preview for
Android, see [Android](android.md). Download them from
[GitHub Releases](https://github.com/NuIIskill/OpenPDF-Studio/releases) or the
[download page](https://openpdf-studio.com/download.html).
The examples below use version 0.4.3; use the filename of the package you downloaded.

## Linux packages

| System | Package |
| --- | --- |
| Fedora 45 | RPM |
| Ubuntu 24.04 and 26.04, Linux Mint 22 and 27, Debian 13, LMDE 7 | DEB |
| openSUSE Leap 16 and Tumbleweed, RHEL 10, Arch Linux and other distributions with glibc 2.38 or newer | [AppImage](#linux-appimage) |

Ubuntu 24.04 and Linux Mint 22 are supported until April 2029. Older releases
such as Ubuntu 22.04, Linux Mint 21 and Debian 12 are not supported.

Wayland is the main platform. The packages also start on X11, but problems that
occur only there have a lower priority.

On Fedora, install the RPM:

```bash
sudo dnf install ./openpdf-studio-0.4.3-1.x86_64.rpm
```

On Ubuntu, Linux Mint and Debian, install the DEB:

```bash
sudo apt install ./openpdf-studio_0.4.3_amd64.deb
```

The RPM uses the distribution's Qt, the DEB brings its own. OCR languages and
ffmpeg come from the distribution; Settings → **Add-on Packages** installs them.

## Linux AppImage

Make the file executable and run it:

```bash
chmod +x OpenPDF_Studio-0.4.3-x86_64.AppImage
./OpenPDF_Studio-0.4.3-x86_64.AppImage
```

The AppImage brings its own Qt and libraries. It is tested on Ubuntu, Linux
Mint, Debian, LMDE, Fedora, openSUSE, RHEL, AlmaLinux and Arch Linux. If it
fails to start, see
[Troubleshooting](troubleshooting.md#linux-startup-and-qt-platform-errors).

On openSUSE, **Add-on Packages** has no install button; use zypper, for example
`sudo zypper install tesseract-ocr-traineddata-deu ffmpeg`. On RHEL, ffmpeg
comes from EPEL.

## Windows installer

Windows 10 (version 1809 or later) or Windows 11 is required. Run
`OpenPDF-Studio-0.4.3-Setup.exe` and follow the installer. The packaged build
includes PDFium, qpdf and Tesseract with German, English and French OCR data.
ffmpeg is an optional component, ticked by default; `Setup.exe /S /NOFFMPEG`
leaves it out of a silent install. Settings → **Add-on Packages** downloads
further OCR languages and ffmpeg into the user profile, and removes them again.
The uninstaller deletes these downloads unless **Downloaded add-on packages** is
unticked; `Uninstall.exe /S /KEEPADDONS` keeps them. While OpenPDF Studio is
running, setup and uninstaller change nothing; a silent setup then ends with
exit code 3. Windows media playback uses the system's DirectShow and Media Foundation
components; Windows N installations may need the Media Feature Pack for playback.

winget runs the same setup silently. New versions arrive there a little later
than on GitHub:

```powershell
winget install nullskill.OpenPDFStudio
```

## Windows portable ZIP

Extract `OpenPDF-Studio-0.4.3-win64-portable.zip` into a writable folder and
start `OpenPDFStudio.exe` inside it. Keep the DLLs and subfolders alongside the
executable; copying only the executable leaves out its dependencies.

The ZIP includes a `config.ini` beside the executable. While that file exists
and is writable, settings are kept there. The installer uses settings in the
user profile instead. Portable mode changes where settings live; recovery
files still use the application's data directory.

## First start and updates

The installer or application asks whether usage is personal or business.
Personal use needs no key. Read [Licensing](licensing.md) for business use and
administrator deployment.

![First-start dialog asking whether the installation is Personal or Business, with Personal preselected](../images/screenshots/first-start-usage.png)

*On packages without an installer declaration, this question appears on first start.
Choose the usage that applies to your installation.*

On first start the application also asks whether it should open PDF files by
default, unless it already does. On Windows, the default-apps settings open
for the final choice.

Follow [Getting started](getting-started.md) to open your first document.
Update checks in Settings → **Advanced** link to a download; install the
replacement package yourself.

![Advanced settings showing automatic update checks, the check interval and the Check now button](../images/screenshots/update-settings.png)

*Settings → Advanced offers Check now for a manual check. Enable automatic checks
to choose an interval; the example has them switched off.*

For a source build, use the separate [Building](../dev/building.md) guide.
