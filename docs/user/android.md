# Android

[README](../../README.md) · [User documentation](../../README.md#user-documentation)

The Android app is a preview. It is the desktop application with a layer for
touch and small screens, so documents, tools and settings work as the other
guides describe. This page lists what is different.

## Installation

The app needs Android 9 or newer on ARM64. Download
`OpenPDF-Studio-0.4.3-preview.1-arm64-v8a.apk` from
[GitHub Releases](https://github.com/NuIIskill/OpenPDF-Studio/releases), open
it and allow the installation when Android asks. Earlier test builds are signed
with another key: uninstall them first.

On first start the app asks whether it should open PDFs by default. Settings →
**Advanced** → **Default PDF Application** asks again.

## Layout

Settings → **Appearance** → **Layout**:

- **Phone**: large buttons above and below the page.
- **Desktop**: tools beside the page, as on the computer.
- **Automatic**: Desktop on tablets, Phone otherwise.

**Vibrate on touch** follows Android's own setting when it is on.

## Touch

- Swipe to scroll. Pinch or double-tap to zoom.
- Press and hold acts as Shift on the desktop: straight lines, frames that keep
  their proportions, moves in one direction. Hold **Save** for Save As.
- With the select or link tool, hold on text to select a word and drag to add
  more. Handles at both ends adjust the selection, a bar offers Copy and Select
  all.
- With the text tool, tap text to edit it or empty space for a new box. Move a
  box by its grip, resize it at the corners.
- The magnifier next to the settings button searches the document.
- On phones, bookmarks open full screen.
- Back closes menus, dialogs, bookmarks, the search, the selection and the
  tool, in that order, then leaves the app.

## Files

Documents open from other apps and from the file picker. Some apps, such as
chat or mail apps, share files read-only: Save then asks where to put a copy.
Printing uses Android's print dialog, sharing Android's share sheet.

If Android ends the app in the background, the open documents come back on the
same page. After a crash the app asks whether to restore them, and Settings →
**Advanced** → **Diagnostics** → **Last crash** shows a report to copy.

## Certificates and add-ons

Digital signatures use certificates in Android's key store. Create one in the
signing dialog or import a `.p12` file there.

OCR in English, German and French is built in. Settings → **Add-on Packages**
downloads other languages and adds your own fonts.

## Not included

- Media playback and embedding.
- Certificates on smart cards or tokens.
- On phones, the settings for keyboard shortcuts and zoom.
- Update checks: new versions come from GitHub Releases.

## Source and licenses

Until it is merged, the code is on the `android` branch. Settings → **About** →
**Licenses** links the commit the app is built from and lists the components
with their licenses.
