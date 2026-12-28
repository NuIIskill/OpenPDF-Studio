# Getting started

[README](../../README.md) · [User documentation](../../README.md#user-documentation)

OpenPDF Studio is a native desktop PDF viewer and editor for Linux and Windows.
Version 0.4.3 is a beta. Each save is checked for structural faults before it
replaces the file; if saving introduced one, the file stays unchanged.

## Open a document

1. [Install OpenPDF Studio](installation.md) and start the application.
2. Choose **Open** (`Ctrl+O`) or drop a file onto the window. Each document gets
   its own tab, which you can drag to another position, out of the window
   into a window of its own, for instance on a second screen, and from there
   back into another window's tabs; `Ctrl+Shift+O` instead
   adds the file's pages to the end of the document in the current tab. Enter
   the opening password if the PDF requires one. An empty tab lists the
   recently opened files; right-click one to open its folder or remove it from
   the list.
3. Read with the **Select** or **Pan** tool. Use the toolbar for single-page
   or grid view and the bookmark panel to jump through the document outline.

![The document view with the PDF page in the centre, tool rail on the left and Edit, Sign, Protect, Export, Organize and History on the right](../images/screenshots/overview.png)

*Choose a page tool on the left or a document action on the right.
The example uses the [NLBK test PDF](https://www.nlbk.niedersachsen.de/download/164891/Test-pdf_3.pdf).*

You can also open `.docx`, `.odt`, `.xlsx`, JPEG, PNG, GIF, BMP, TIFF and WebP files.
They are converted locally in the background and open as unnamed PDF working
copies. Saving asks for a PDF filename; the original file is never rewritten.
Office import needs zlib, and some image formats need additional image plugins.
See [Editing](editing.md#opening-word-opendocument-excel-and-images) for import limits.

## Find, zoom and present

- `Ctrl+F` opens the find bar. Enter and Shift+Enter move between matches;
  the hit counter shows your position.
- Scanned pages are searched too, by the same rules as text: OCR reads them
  during the first search, which therefore takes a few seconds per page;
  later searches are instant.
- Use the zoom buttons, `Ctrl++`, `Ctrl+-` or Ctrl+mouse wheel to zoom.
  Wheel action, step size and zoom towards the pointer can be changed in Settings.
- `F5` starts presentation mode. It shows unsaved changes too, and embedded
  video and sound play there. Escape closes a playing video, then the
  presentation.
- On a touch screen, use your [fingers](#touch-screens).
- Open document information from the status bar to inspect file details,
  encryption, permissions, signatures, form fields, attachments and PDF/A status.
  The signature shield and encryption lock provide direct access to those details.

## Touch screens

Fingers work on tablets and touch screens without any setting. Mouse, touchpad
and pen work as before.

- Swipe to scroll and spread two fingers to zoom. With **Select** or **Pan**, a
  double tap zooms in and back out.
- With **Select**, hold on text to mark a word and drag on to mark more. The
  grips at both ends adjust the marked text, and a bar offers **Copy** and
  **Select all**.
- With the **Text** tool, tap text to edit it or an empty place for a new box.
  Move an open box by the round grip above it and resize it at its corners.
- With the **Text**, **Image** and **Draw** tools, holding stands for the Shift
  key. Lifting the finger without moving it opens the context menu, if there is
  one.
- Hold **Save** to save under another name. Hold **Undo** or **Redo** to frame
  what the step changed.
- In lists and the page organizer, swipe to scroll and hold an entry before
  dragging it.

What you type into stays above the on-screen keyboard.

## Make and save a change

Enable **Edit Mode** to change existing content. Use the **Text** tool to edit
text or drag a new text box, **Notes** for comments, **Draw** for pen and
highlighter, and the page organizer for page operations. See [Editing](editing.md).

`Ctrl+S` saves the current document; `Ctrl+Shift+S` saves it under another name.
Edits and page changes use working copies until you save. Undo (`Ctrl+Z`),
redo (`Ctrl+Y`) and **History** let you review changes and restore earlier states.
With Shift held, undo and redo frame what the step changed on the page.
After a crash, the next start offers recoverable documents and their history.

![Change history showing the opened test PDF, added and edited notes, and controls for Undo, Redo and returning to a previous state](../images/screenshots/change-history.png)

*History lists changes newest first. Select an earlier entry to return to that
state, or use Undo and Redo for individual steps.*

Use [Signatures](signatures.md) for signing and [Export](export.md) for other
formats and printing. Export includes unsaved document changes.

## Customize the application

Settings offers light and dark themes, keyboard shortcuts, zoom behavior and
language selection. Besides English, the interface is available in German,
French, Spanish, Italian, Portuguese, Dutch, Polish, Russian, Chinese,
Japanese and Korean. **Customize Tools** reorders or hides tools in the rail.

![Appearance settings with System, Light and Dark theme choices and navigation to language, shortcuts and zoom settings](../images/screenshots/appearance-settings.png)

*Settings → Appearance selects the theme; the other settings pages are listed on the left.*

The search field above the page list (`Ctrl+F`) keeps only the pages that
contain the typed words, opens the first and marks the matching option; `Esc`
clears it.

Settings → **Advanced** can check for updates manually or at a chosen interval.
The check compares repository tags and links to the download page; it never
downloads or installs an update. Automatic checks can be switched off there.

Settings → **Security** decides whether clicking a link in a document asks
first, opens the browser right away or does nothing.

Settings → **Add-on Packages** adds and removes OCR languages and ffmpeg: on
Linux through the distribution's package manager, on Windows as a download.

**Save preferences** under Settings → **Advanced** keeps the window and panel
layout including the width of the bookmark panel, the tool rail, the chosen signature profile and certificate, and in the
export dialog the open format groups and **Compress images**. With it
off, the application starts with its defaults each time.

**Interactive UI** below it decides whether anything in the notes panel and
the field kinds of the form fields tool wiggle to show how they work: yellow
(the default) only the first time, checked every time, unchecked never.

On first use, the installer or application asks whether usage is personal or
business. Personal is preselected. This relates to the separately licensed
Rich Media component; see [Licensing](licensing.md).

If a feature is missing or a document does not open correctly, see
[Troubleshooting](troubleshooting.md).
