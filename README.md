# OpenPDF Studio

A native Qt 6 PDF viewer and editor for Linux, Windows and Android (preview).
Read PDFs, edit existing text, fill in forms, organize pages, annotate, redact,
sign and export documents in one application. Word, OpenDocument, Excel and
image files open as PDF working copies, converted locally.

Current version: **0.4.3, beta**. Each save is checked for structural faults
before it replaces the file; if saving introduced one, the file stays unchanged.
The [roadmap](docs/ROADMAP.md) lists the stages up to 1.0.

![OpenPDF Studio displaying the NLBK test PDF, with editing tools on the left and document actions on the right](docs/images/screenshots/overview.png)

*The document view. See [Getting started](docs/user/getting-started.md).
Sample document: [NLBK Niedersachsen test PDF](https://www.nlbk.niedersachsen.de/download/164891/Test-pdf_3.pdf).*

A [70-second trailer](https://youtu.be/pCZNVfIaFIk) on YouTube shows the main features.

## Key features

- Read several documents in tabs, which can be pulled out into windows of their
  own and dropped back, search text, also on scanned pages, browse
  bookmarks and present pages; an empty tab lists the recently opened files.
- Use fingers on tablets and touch screens: swipe, zoom with two fingers, hold
  on text to mark it, and move and resize with grips.
- Edit text in place, also turned text, with font, size, style and colour for a
  whole box or only the selected characters; add text and images, drag images
  from page to page, take stacked copies of an image apart, draw and highlight.
- Leave notes on the page or linked to text, in colours of your own, and manage
  them in the notes panel; linked notes move along with their text.
- Edit scanned pages like text through OCR in up to 12 languages
  (experimental); words you leave alone stay as scanned, what you type takes
  the scan's font, size, style and ink, and a box you move, resize or recolour
  keeps the scan's ink.
- Fill in forms with format checks and calculations; the Form fields tool adds
  fields by dragging them onto the page and edits existing ones.
- Redact text, images and drawings for good, checked before the file is written.
- Reorder, rotate, insert, delete and merge pages, or append another file's pages,
  with undo, history and crash recovery; undo or redo with Shift held frames
  what the step changed.
- Place handwritten or digital signatures, see each signature's status on the page,
  and manage passwords and permissions; restricted PDFs follow their permissions.
- Export to PDF, PDF/A-2b, Word, OpenDocument, Excel, PNG, JPEG, TIFF, WebP,
  plain text, Markdown or HTML, and print with a preview, several pages per
  sheet or as a poster over 2, 4 or 9 sheets.
- Play, embed and open video and audio, also in presentation mode, through the
  separately licensed Rich Media module.
- Add or remove OCR languages and ffmpeg in Settings > Add-on Packages, through
  the package manager on Linux and as a verified download on Windows.
- Choose light or dark themes, customize shortcuts and tools, and use English
  or one of 11 translations.

Feature availability depends on the components included in a build. The
[user documentation](#user-documentation) explains workflows and limitations.

## Supported operating systems

| System | Packages |
| --- | --- |
| Fedora 45, x86_64 | RPM |
| Ubuntu 24.04 and 26.04, Linux Mint 22 and 27, Debian 13, LMDE 7, x86_64 | DEB |
| openSUSE Leap 16 and Tumbleweed, RHEL 10, Arch Linux and other distributions with glibc 2.38 or newer, x86_64 | AppImage |
| Windows 10 (1809 or later) and Windows 11, x86_64 | Installer and portable ZIP |
| Android 9 or newer, ARM64 | APK (preview) |

Wayland is the main platform on Linux; X11 works, but is not a priority. Ubuntu
24.04 and Linux Mint 22 are supported until April 2029.

## Installation

Download a package from [GitHub Releases](https://github.com/NuIIskill/OpenPDF-Studio/releases)
or the [website](https://openpdf-studio.com/).

On Linux, install the RPM or DEB with your package manager, or run the AppImage:

```bash
sudo dnf install ./openpdf-studio-0.4.3-1.x86_64.rpm
sudo apt install ./openpdf-studio_0.4.3_amd64.deb
# Alternatively:
chmod +x OpenPDF_Studio-0.4.3-x86_64.AppImage
./OpenPDF_Studio-0.4.3-x86_64.AppImage
```

On Windows, run `OpenPDF-Studio-0.4.3-Setup.exe`, use
`winget install nullskill.OpenPDFStudio`, or extract
`OpenPDF-Studio-0.4.3-win64-portable.zip` and start `OpenPDFStudio.exe`.
The setup offers ffmpeg as an optional component. See
[Installation](docs/user/installation.md) for details.

On Android, open `OpenPDF-Studio-0.4.3-preview.1-arm64-v8a.apk` and allow the
installation when Android asks. See [Android](docs/user/android.md) for what
differs on a phone.

## Licensing

The **Core** is dual-licensed under **GPL-3.0-only** or the **OpenPDF Studio
Commercial License**, which requires a separate written agreement. The Core
contains the viewer, editor, annotations, organizer and exporters.

The **Rich Media module** is source-available under the **OpenPDF Studio
Business License**: personal use is free; business use requires a Business
License after a 30-day evaluation. See [Licensing](docs/user/licensing.md),
the [license overview](LICENSE) and the [licensing map](LICENSES/README.md)
for the terms and component boundaries.

## User documentation

| Guide | Contents |
| --- | --- |
| [Getting started](docs/user/getting-started.md) | First document, navigation, settings and saving |
| [Installation](docs/user/installation.md) | Linux packages, Windows setup and portable mode |
| [Android](docs/user/android.md) | The preview: installation, touch, what is not included |
| [Editing](docs/user/editing.md) | Text, scans, images, annotations, notes, forms, redaction, pages and media |
| [Signatures](docs/user/signatures.md) | Handwritten and digital signatures, certificates and trust |
| [Export](docs/user/export.md) | PDF, PDF/A, Word, OpenDocument, Excel, images, text, Markdown, HTML and printing |
| [Licensing](docs/user/licensing.md) | Core, Rich Media, personal use and business licensing |
| [Troubleshooting](docs/user/troubleshooting.md) | Missing features, rendering, OCR, media and recovery |

## Developer documentation

| Guide | Contents |
| --- | --- |
| [Architecture](docs/dev/architecture.md) | Startup, document state, rendering, saving and recovery |
| [Building](docs/dev/building.md) | Linux builds, Windows cross-builds and CMake options |
| [Dependencies](docs/dev/dependencies.md) | Required libraries, optional features and build defines |
| [PDF engine](docs/dev/pdf-engine.md) | PDFium, coordinate spaces, editing and qpdf |
| [Rich media](docs/dev/rich-media.md) | Module integration, playback, embedding and deployment |
| [Testing](docs/dev/testing.md) | Headless commands, screenshots and regression checks |
| [Releasing](docs/dev/releasing.md) | Versions, translations, Linux and Windows packaging |

See [CONTRIBUTING.md](CONTRIBUTING.md) for contribution guidelines, code rules
and security reporting.
