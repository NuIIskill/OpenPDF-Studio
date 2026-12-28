# OpenPDF Studio for Android

The desktop app (`../../src`) built for Android with Qt Widgets, plus a layer
for touch and small screens. The rules in `../../CLAUDE.md` apply here too.

## Build

```bash
./build.sh                 # debug APK for the emulator (x86_64) → dist/
./build.sh arm64           # for devices; `all` builds both
./build.sh release arm64 1 # signed preview 1
```

Releases are signed with the key from `scripts/make-key.sh`
(`~/.config/openpdf-android/release.jks`, not versioned). Every later version
needs the same key. Version codes: 0.4.1-preview.2 is 40102, 0.4.1 itself
40199, so it installs over its previews. The license screen links the source
as the commit the APK was built from: build releases from a pushed commit and
keep it on the branch.

Tools and libraries go to `.toolchain/`, which is not versioned:
`scripts/fetch-tools.sh` (JDK, Gradle, Qt with Image Formats for TIFF and WebP,
PDFium), `scripts/fetch-sdk.sh` (Android SDK and NDK, after accepting Google's
terms), `scripts/build-qpdf.sh` and `scripts/build-ocr.sh <abi>` (Leptonica,
Tesseract; the models go to `android/assets/tessdata/`). GnuTLS is not built:
digital signatures use Android's keystore and crypto (`KeystoreCertificates`).
Qt's Android build has no OpenSSL, so https goes through `HttpsNetwork`.

Without a device, `cmake -S . -B build/mobile-host -G Ninja
-DPDFium_DIR=../../third_party/pdfium/linux-x64` builds the phone layout for
the host.

## Rules

- Changes in `src/` sit behind `OPENPDF_MOBILE`. Without it the desktop build
  is unchanged.
- The desktop's own touch layer (`DocumentTouch`, `FingerScroll`, `PickList` and
  the others the CMake files list under `NOT OPENPDF_MOBILE`) is not built here:
  `mobile/` has classes of the same names. Of it only `Finger` is shared.
- Android ties the right to a document to the exact text of its address, and Qt
  passes addresses on rewritten. Documents are read and written through
  `Documents` (`Documents.java`), never through `QFile`. Test saving with spaces
  and umlauts in the name, from the picker's recent files and from another app.
- Documents are saved only through `DocumentView::saveToFile`. `FileAccess`
  copies finished files to and from `content://` URIs.
- `QDrag` crashes in Qt 6.12.1 on Android (`QtDragManager`), use `PageDrag`
  and `RowDrag`.
- The desktop's update check is off: its download page has nothing for Android.
- Qt must not start through an activity alias, it does not load its libraries
  then.
- Touch feedback goes to the vibrator as touch usage: Samsung plays nothing
  for `performHapticFeedback`.
- `DefaultApp` opens Android's window straight away and explains only what
  went wrong. Another default app is cleared in its own settings, which
  removes all of its defaults. An app shown at the top of the window stays
  there, and one tapped below it opens just once: the user then chooses the
  top app with "Always" and clears it. Which app is at the top cannot be read
  beforehand.
- What is typed into a panel is taken over before the next touch or the back
  key acts (`ToolSheets::takeTyped`, `NoteSheet::takeOver`), or it is lost.
- `FingerScroll` opens a widget's context menu when it is held and brings a
  slider's knob to the finger. `ContextMenu` leaves out what is not possible.
- Dialogs do not follow the screen's safe area once `KeyboardLift` has moved
  them: Qt would push what reaches over the top back into view.
- Keep typing cheap: `layoutChanged` comes with every rendered tile, so what
  hangs on it does nothing when nothing moved (`EditController::framePlaced`).
- After Android's file picker Qt has no active window and nothing gets the
  focus until `DialogFitter` activates one. Mouse events made from touches give
  no focus on a click.
- PDFium is not thread safe. `RenderThreads` gives every thread a copy of the
  library of its own (`PdfiumCopy`), never share a handle between them.
- `QtActivity.java` and `QtApplication.java` are copies of Qt's template,
  compare them on a Qt update.

## Layout

```
mobile/         the touch layer
  Look          phone or desktop layout, switched at runtime (Mobile::rescale)
  AdaptiveLayout
                bars and panels, stacked below 700 dp width
  DocumentTouch, FingerScroll, PinchView
                swipe, tap, drag and pinch on the page
  TextTouch     the text tool by touch; the editor keeps focus between boxes,
                as Qt closes the keyboard on every focus change
  HeldShift, HeldStep, HeldClick
                press and hold acts as Shift
  PageMark, MarkGrips
                text selection with handles
  ToolSheets    the tool in hand on a phone: a strip below the page (NoteSheet,
                RedactStrip, FieldStrip, SheetLook) in place of the desktop's
                panel, which opens as a list over the whole screen (ListSheet);
                also the word and the way out while a signature waits for its place
  FingerSize    fingertip size for small buttons made for a pointer
  PickList, FontList
                lists to pick from by finger; the fonts with the user's own on
                top and without Noto's fonts for a single script
  FileAccess    content:// documents, sharing and printing
  DocumentPlace the folder a document lies in, for the document information
  PrintFit      pages for Android's print dialog
  DefaultApp    the default PDF app prompt
  LastExit      why Android ended the app last time
  BackKey       the back key
  PdfiumCopy, RenderThreads
                pages rendered on several threads, a PDFium for each
  KeystoreCertificates, CmsMessage, Der
                certificates in Android's keystore, the signature's CMS
                (`KeyFile.java` reads .p12 files that Android 10 and 12 cannot)
  HttpsNetwork  https over Android's own TLS
  OwnFonts      the user's fonts, in the settings
  KeyboardLift  dialogs move up from under the keyboard
  Squeeze, DialogFitter, SignFit, DialogLook
                dialogs on narrow screens
  Words         texts the desktop does not have
android/        manifest, launcher icon, Java helpers, Gradle
resources/      bundled fonts, icons
scripts/        toolchain and libraries
```
