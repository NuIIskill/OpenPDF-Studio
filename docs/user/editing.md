# Editing

[README](../../README.md) · [User documentation](../../README.md#user-documentation)

Enable **Edit Mode** before changing existing page content. The file you opened
stays untouched until you save. Use `Ctrl+S` to save, `Ctrl+Shift+S` to choose
another name, and undo, redo or **History** to review your changes.
`Ctrl+Shift+Z` and `Ctrl+Shift+Y`, or Shift with a click on the undo and redo
buttons, take the step and frame what it changed on the page until Shift is
released. In an open text box they step through what was typed there.

Every opened document starts without Edit Mode. To open documents ready for
editing, clear **Open new documents in reading mode** under Settings →
**Security**.

## Existing text and new text

With the **Text** tool, click a text run and type into the inline editor.
Text is written back as vector content. Characters retain the original font,
size, colour and style where possible; characters the font cannot encode use
a fallback font. Use the format bar and text properties to adjust formatting.
With part of the text selected, font, size, bold, italic, underline and colour
change only that part.

Text that runs up, down or upside down on the page gets the same frame as
other text, turned with it: drag its edge to move it, drag a handle to make it
larger or smaller. You type in a small upright window beside it that points to
it, and the text changes in place as you type. Drag the window aside if it is
in the way; it moves along when you move the text.

![A paragraph selected in the inline editor, with its blue text frame and the font, size, colour and alignment controls above it](../images/screenshots/inline-text-editing.png)

*The open text block has a blue frame. Its formatting controls appear above the page.*

If automatic paragraph detection selects the wrong area, hold Shift and drag
a frame around the characters you want to change. This can select part of a
text run. To add text, drag a new box with the Text tool and type into it.
The **Select** tool selects text for copying; hover highlighting indicates
editable content.

Text drawn several times on one spot, as for a glow or a darker look, is edited
as one: every copy follows. A sign over it shows how many copies there are.
Holding Shift over it lists them, and a copy dragged out of the list moves
alone; drop it back on its spot to put it back.

PDFs contain positioned page content, so editing does not provide Word-style
reflow of an entire document. A notice appears when an edit cannot match the
page exactly. qpdf is needed to preserve original page content during text saves.

## Scans and OCR

Editing scanned pages is experimental in this beta.

When a page has no usable text, the editor falls back to OCR if Tesseract is
included in the build. A scanned page is read once, a few seconds after it
is in view with the text tool chosen or when the search reaches it, and is then
edited like text: the same paragraphs, Shift frames and selections. Recognition and font matching are approximate;
check characters, line breaks and background after saving. OCR copes with
shadows, grey paper and pages scanned a few degrees askew. All installed
languages of the 12 that Settings → **Add-on Packages** offers are used; a
language added there counts at the next click. Without any, a notice leads to
that page.

Words you leave alone stay the scan's own pixels, and what you type takes the
scan's font, size, style and ink. A box that is moved or given another font
size, colour or spacing keeps that ink, and a box made narrower breaks its
lines at its edge. Bold, italic, another font or a box turned by hand set the
text anew in the matched font.

## Images, drawings, notes and links

| Tool | Actions |
| --- | --- |
| Image | Insert an image; move, scale, rotate, replace, copy, paste or delete an existing page image |
| Draw | Use pen, highlighter and eraser with adjustable colour and width; strokes save as vector paths |
| Notes | Click the page for a note there (with a note open, a click only closes it; an empty note a click made goes again when you click away), or click + and drag the new note out of the panel onto the page; let go over text to link the sentence, or drag over text to link exactly that (with a note open, it moves that note's link); drag a card, marker or the note's box to move it; a linked note goes along when its text is moved; give it a color from the swatches, or mix your own and drag it onto a note or into a free place to keep it; drag a swatch onto another to swap them or onto a free place to move it; Del, or the x that shows after resting on a swatch, removes it; right-click a free place to mix a color into it |
| Link | Select text, click Link, enter the address and choose Set Link; edit or remove existing links by right-clicking them |
| Bookmark | Navigate the outline; add the current page, rename, remove and reorder bookmarks; drag the panel's edge to make it wider or narrower |

Existing images are changed in place, preserving their ordering relative to
text. An image can be dragged onto another page and keeps its size there; held
near the edge of the view, the view scrolls on under it. A handle pulled past
the page's edge lets the image reach over it, cut at that edge in the saved
file. Copies of a picture drawn on the same spot, as for a glow, are one image;
a sign over it shows how many. Holding Shift over it lists the copies by blend
mode. Drag a copy out of the list to move it alone, and drop it back on its
spot to put it back.
Bookmark changes require qpdf.

## Forms

Fill in a form with the **Select**, **Pan** or **Bookmark** tool; Edit Mode is
not needed. Click a field to type into it or to choose its value. Tab moves to
the next text field, Enter confirms (`Ctrl+Enter` in a field with several
lines) and Escape cancels. An entry that does not match the field's format or
range is not taken, and a note under the field says why. Empty required fields
have a red frame, and calculated fields such as sums follow every entry.

With Edit Mode on, the **Form fields** tool adds and changes fields. Drag a
text field, check box, radio button, drop-down or list box from its panel onto
the page, or click one and then click or drag on the page; Escape cancels. A
drag on the page draws a field of the kind used last. Click a field to select
it, then drag it to move it, pull a corner to resize it, or press Delete to
remove it. The panel sets the field's name, options, format and calculation;
only a new field can change its type. **More settings** adds read-only, font
size and an allowed range. Every entry and field change appears in
**History**. Designing fields requires qpdf.

## Organize pages

Open the page organizer to reorder pages by drag and drop, rotate or delete
pages, insert blank pages, or merge another PDF. It also works with encrypted
documents after their passwords are supplied. Page operations use a session
working file; saving commits them to the chosen destination. Vector organizer
output requires qpdf.

![Page organizer showing three page thumbnails, the first page selected, and controls to move, rotate, delete and save pages](../images/screenshots/page-organizer.png)

*Select a page to enable its actions, or drag its dotted handle to reorder it.
This example repeats the test page three times.*

## Passwords and permissions

The protection dialog sets or removes an opening password and permissions for
printing, editing content, copying, comments, forms, page assembly and
accessibility, with a separate permissions password. AES-256, AES-128 and RC4
are available. Protection changes require qpdf and take effect on save.

OpenPDF Studio follows the permissions of a restricted PDF itself. A refused
action asks for the permissions password; once entered, the document is
unrestricted until it is closed. Without high-quality printing, pages print at
150 dpi. Settings > Security > Follow document permissions turns this off.

![Protect dialog with password protection enabled, masked example passwords and AES-256 selected](../images/screenshots/password-protection.png)

*Enable password protection and confirm the password. The Permissions tab controls
reader restrictions; Apply stages the change for the next save.*

Passwords are held in memory and are not stored in recovery history. After a
crash, a pending protection change returns as unprotected; set it again before
saving. Opening an already encrypted PDF may require entering its password again.

## Opening Word, OpenDocument, Excel and images

`.docx` and `.odt` are read directly and converted into PDF without an external
office application or uploading the file. Paragraph and character formatting,
headings, lists, tab stops, tables with borders and shading, embedded pictures,
page size, margins, fixed boxes, tables of contents with their links, and
headers and footers with their page numbers are supported, and from Word files
also framed paragraphs such as a drop cap. Both formats require zlib in the
build.

Footnotes, multi-column layout, tracked changes, borders around paragraphs and
fields other than page numbers are omitted. Every page takes the page size of
the first section and leaves the room the tallest header and footer need.
Reflow and fixed box positions can differ from Word. Legacy `.doc`, `.rtf`,
`.xls` and `.pptx` are not supported.

`.xlsx` and `.xlsm` workbooks open as Excel would print them: every visible
sheet on its own paper size with its print area, page setup, number formats,
fonts, fills, borders, merged cells, turned text, repeated title rows and
columns, and header and footer. Formulas show the result Excel last saved.
Pages without any content are left out. Charts, pictures, text boxes, the
colors of table styles, conditional formatting and comments are omitted, and
dashed borders are drawn solid.

JPEG, PNG, GIF, BMP, TIFF and WebP open as image pages. JPEG bytes are embedded
without another lossy encode; other formats retain their pixels. TIFF and
WebP depend on the available Qt image format plugins. All converted documents
open as unnamed PDF working copies, leaving the source unchanged.

## Redacting

The **Redact** tool, below **Draw**, removes content for good. Drag a box over
everything that has to go. Each box gets a number on the page and a card in
the panel, where it can be selected or removed. Dragging always draws a new
box, also over another one or from beside the page. Click a box to select it,
then drag it to move it, pull a corner to resize it, or press Delete to remove
it. Every box is a change like any other: it appears in **History**, can be
undone and redone and comes back after a crash.

The boxes are carried out when the document is saved, with `Ctrl+S` or Save
As. Exporting and printing carry them out as well. Text, image pixels, drawn shapes, comments
and links under each box are taken out of the file and the box becomes a black
bar, while the rest of the page keeps its selectable text. A page whose
content under a box cannot be cut out this way, such as text inside an
embedded graphic, becomes an image of itself. The result is checked before it
is written, and nothing is saved if anything under a bar is still readable.
A redacted file keeps only its pages: bookmarks, form fields, attachments and
document metadata are left out.

## Rich media

The separately licensed Rich Media module plays embedded video in the page
and inserts new video with a poster. Choose **Rich Media**, drag a frame and
pick the file. Dropping video onto a page places it there; dropping between
pages creates a page for it, and opening a video with **Open** (Ctrl+O) makes
a new document of that one page. Select a medium with the tool to move it, resize
it with its handles, replace it through the context menu, or delete it.
Media changes participate in undo, history and recovery.

![Rich Media panel with poster selection, activation mode, autoplay, loop, mute and playback control options](../images/screenshots/rich-media-panel.png)

*The Rich Media tool opens this panel. Its options apply to the next insertion;
Update applies changed options to a selected medium.*

The first playback of existing media asks for permission, with trust limited to
that document and session. Only embedded assets play; media pointing to an
external path or URL is refused. Settings chooses in-app or external playback;
an in-app failure does not silently launch another player.

H.264 in MP4 is the intended insertion format. Other codecs prompt for a
conversion when an encoder is available: Windows uses its system encoders with
ffmpeg as fallback, and Linux uses ffmpeg. Settings → **Add-on Packages** adds
or removes ffmpeg. A playback failure may offer a 1080p
playback copy or an external player; the document retains the original asset.
Escape or a right click closes the player.

In presentation mode (`F5`) media plays on click, and media set to start with the
page or to autoplay starts when its page appears. In the document view nothing
starts by itself. Export has no switch to keep or drop media. See [Licensing](licensing.md) for the module's terms.

## Current limits

Form scripts other than formats, ranges and simple calculations do not run.
Use the [signature guide](signatures.md) for signing and the
[export guide](export.md) for output formats. If a tool is missing, check [Troubleshooting](troubleshooting.md).
