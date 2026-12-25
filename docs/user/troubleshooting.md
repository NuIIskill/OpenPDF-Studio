# Troubleshooting

[README](../../README.md) · [User documentation](../../README.md#user-documentation)

Start with the application version, operating system, package type and exact
error. Version 0.4.1 is a beta and saving replaces the original file, so
reproduce an editing or saving problem on a backup. For source builds, consult [Dependencies](../dev/dependencies.md).

## No PDF opens or a feature is missing

PDFium is the only PDF backend and a source build does not configure without
it. Run `packaging/fetch-pdfium.sh` and configure again.

| Missing feature | Check |
| --- | --- |
| PDF export controls, vector organizer save, bookmarks or protection | qpdf was found during configuration |
| Saving, exporting or printing with redaction boxes | qpdf was found during configuration |
| Designing form fields | qpdf was found during configuration |
| Digital signing | qpdf and the platform signing dependencies; GnuTLS and p11-kit on Linux |
| Rich Media tool | Module enabled and present, qpdf available, plus Qt Multimedia on Linux |
| Editing a scan | Tesseract compiled in and OCR language data available |
| Opening `.docx`, `.odt` or `.xlsx` | zlib included in the build |
| TIFF or WebP import | Qt image format plugins installed or packaged |
| Printing | Qt PrintSupport included and an operating-system printer configured |

If a tool was hidden, use **Customize Tools** to show it again.

![Customize Tools menu with visibility checkboxes beside each tool and drag handles for reordering](../images/screenshots/customize-tools.png)

*Open the plus button at the bottom of the tool rail. A checked tool is visible;
Reset to default restores the standard arrangement.*

## Linux startup and Qt platform errors

The Linux application defaults to Wayland unless `QT_QPA_PLATFORM` is set.
Check that a Wayland session and the Wayland Qt plugin are available. The
AppImage removes X11/XCB support during packaging, so it needs Wayland.
A native build may use another Qt platform if that platform's plugins are installed.

For a source build, launch from a terminal to capture startup errors. An
AppImage that crashes at startup may need to be rebuilt with the packaging
script and system `patchelf` 0.18 or later; see [Releasing](../dev/releasing.md).

## Windows startup

Keep the executable, DLLs and plugin folders together. Re-extract the complete
portable ZIP if files were moved individually. Media Feature Pack components
can be absent on Windows N; the application should still start, though media
playback or conversion can be unavailable.

## Text selection, OCR and layout

If a click chooses the wrong paragraph, use Shift+drag to select the intended
characters. Scanned text needs OCR; check under Settings → **Add-on Packages**
that a language is installed. On Windows the bundled languages sit in
`share/tessdata` next to the executable; after the first change there, all of
them are read from the user profile. OCR errors and approximate font matching
need review.

For imported Word or OpenDocument files, compare the result with the original.
Footnotes, columns, tracked changes, borders around paragraphs and fields other
than page numbers are not supported. A frame Word sets at a fixed place of the
page is moved beside its paragraph where it would cover text. See
[Editing](editing.md) for details.

## Digital signatures and certificates

If digital signing is unavailable, check the build dependencies first. On
Linux, ensure the token's provider is registered with p11-kit; on Windows,
ensure the certificate is available in the certificate store. A self-signed
certificate can be created in the dialog for local testing.

An untrusted signer does not necessarily mean the file was changed. Review the
verification result and certificate identity before adding local trust. After
editing signed content, verify the saved file again. See [Signatures](signatures.md).

If saving fails because the timestamp server does not answer, check the
connection, or undo the signature and place it again with another server or
without a timestamp.

## Video does not play

The module plays only embedded assets and asks before first playback of
existing media in each document. A reference to an external file or URL is
refused. In presentation mode, media that is set to start with its page starts
by itself only when Settings → **Media Playback** is set to OpenPDF Studio.

For a decoder failure, use the offered 1080p playback copy or explicitly
choose an external player. In-app playback settings do not silently fall back
to an external process. H.264 in MP4 is the intended format; Linux conversion
needs ffmpeg and playback needs a working Qt Multimedia backend. On Windows,
system encoders are used first with ffmpeg as fallback. Without ffmpeg, add it
in Settings → **Add-on Packages**. Copy the diagnostic
details from a playback error when reporting it.

![Media Playback settings offering In OpenPDF Studio, System player and Custom command](../images/screenshots/media-playback-settings.png)

*Settings → Media Playback chooses where media opens. Check this selection when
a file opens in a different player than expected.*

## Saving and exporting

Check the destination folder's permissions, available disk space and whether
another program has locked the file. Try **Save As** to a writable folder.
Saving stages the PDF and atomically replaces the destination only after
writing succeeds. See [Export](export.md) for page ranges, output options and
format limitations.

After a crash, accept the recovery offered on the next start and inspect the
recovered document before saving. Enter opening passwords again as needed.
Pending protection passwords are not persisted; reapply protection before saving.

## Settings and reports

Open Settings → **About** to find the running version and the configuration file
the application is using. Include the version when reporting a problem.

![About settings showing the application name and version 0.3.7](../images/screenshots/about-version.png)

*Check Settings → About for the running version before reporting a problem.*

Settings use a writable `config.ini` beside the executable when present;
otherwise they use the platform's generic configuration directory under
`OpenPDF/OpenPDFStudio/config.ini`. On Linux this is normally
`~/.config/OpenPDF/OpenPDFStudio/config.ini`. `OPENPDF_CONFIG` overrides the
location. Recovery files use Qt's application data directory, in `session/`,
independently of portable settings.

For a problem that is hard to describe, turn on **Enable debug logging** under
Settings → **Advanced** and reproduce it. Messages at the chosen log level go
to `openpdf-studio.log` beside `config.ini`; Settings → **About** shows its
path. Above 5 MB the file is moved to `openpdf-studio.log.1` at the next start.
Check the log for file names before attaching it to a report.

Report reproducible bugs through [GitHub Issues](https://github.com/NuIIskill/OpenPDF-Studio/issues)
with the version, package, steps, expected result and actual result. Attach
only a non-sensitive example you are allowed to share. Report security issues
privately to [nullskilll@gmail.com](mailto:nullskilll@gmail.com).
