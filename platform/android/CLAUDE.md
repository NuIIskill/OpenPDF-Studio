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
`scripts/fetch-tools.sh` (JDK, Gradle, Qt, PDFium), `scripts/fetch-sdk.sh`
(Android SDK and NDK, after accepting Google's terms), `scripts/build-qpdf.sh`
and `scripts/build-ocr.sh <abi>` (Leptonica, Tesseract; the models go to
`android/assets/tessdata/`). GnuTLS is not built, so there are no digital
signatures.

Without a device, `cmake -S . -B build/mobile-host -G Ninja
-DPDFium_DIR=../../third_party/pdfium/linux-x64` builds the phone layout for
the host.

## Rules

- Changes in `src/` sit behind `OPENPDF_MOBILE`. Without it the desktop build
  is unchanged.
- Documents are saved only through `DocumentView::saveToFile`. `FileAccess`
  copies finished files to and from `content://` URIs.
- `QDrag` crashes in Qt 6.12.1 on Android (`QtDragManager`), use `PageDrag`
  and `RowDrag`.
- The desktop's update check is off: its download page has nothing for Android.
- Qt must not start through an activity alias, it does not load its libraries
  then.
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
  FileAccess    content:// documents, sharing and printing
  PrintFit      pages for Android's print dialog
  DefaultApp    the default PDF app prompt
  LastExit      why Android ended the app last time
  BackKey       the back key
  Squeeze, DialogFitter, SignFit, DialogLook
                dialogs on narrow screens
  Words         texts the desktop does not have
android/        manifest, launcher icon, Java helpers, Gradle
resources/      bundled fonts, icons
scripts/        toolchain and libraries
```
