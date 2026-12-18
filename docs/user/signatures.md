# Signatures

[README](../../README.md) · [User documentation](../../README.md#user-documentation)

The signing dialog supports handwritten signature images and certificate-based
digital signatures. A handwritten image changes the page's appearance; a
digital signature also records a cryptographic signature over a PDF revision.

## Place a handwritten signature

1. Open the signing dialog and choose **Add signature**.
2. Draw a signature, type your name or import an image. Adjust colour and
   line width where offered.
3. Save it as a reusable template if desired, then choose **Place** and position
   it on the page. Adjust its size and location and save the document.

![Add signature dialog with Type selected, the example name Alex Example, and Save and Place buttons](../images/screenshots/handwritten-signature.png)

*Type creates a signature appearance from a name. Choose Place to position it in the PDF.*

## Sign digitally

1. Finish the content changes you want included in the signature.
2. Open **Sign digitally** and select a certificate. A new self-signed
   certificate can be created through **New certificate…**.
3. Choose or create an appearance profile for name, date, reason, location
   and logo, or enable **Invisible signature** in **Advanced**.
4. Place a visible signature, or choose **Sign** for an invisible one.
5. Save the PDF. Pending digital signatures are written during saving.

![Sign digitally tab with certificate selection, appearance profile, invisible signature and trusted signer controls](../images/screenshots/digital-signature.png)

*Choose a certificate at the top and an appearance profile below it.
This example has no certificate installed, so Place is disabled.*

Digital signing requires qpdf and, on Linux, GnuTLS and p11-kit. Linux uses
PKCS#11 providers through p11-kit and local certificate files; Windows uses
the Windows certificate store. A token or smart card must be available through
the corresponding platform provider.

Signatures are added as incremental updates, allowing earlier signatures to
remain valid when another signature is added without rewriting signed content.
Editing signed page content can affect signature validity. Inspect the saved
file and its signature status after changes.

### Add a timestamp

**Advanced → Add timestamp** has a timestamp server confirm when the document
was signed. Without it, the time comes from the clock of your computer. A
signature with a trusted timestamp stays valid after its certificate expires.

The server is contacted when you save and receives a checksum of the signature,
not the document. DigiCert's public server is preset; enter another address
under **Timestamp server**. If the server does not answer, the file is not
saved and the signature stays pending.

### Lock the document

**Advanced → Lock document after signing** ends all changes to the document,
including comments, form entries and further signatures. Reading, printing and
copying stay possible. Other programs may still change the file, but the
signature then shows as invalid. To unlock the document, remove the signature.

## Verify signatures and manage trust

Open document information from the status bar, or click its signature shield,
to see verification results. A visible signature also carries a shield on the
page; click the signature to see its result, the certificate details, or to
verify it again. An untrusted certificate can be trusted on this
computer after confirming its identity. The stored trust identifies the
certificate by its SHA-256 fingerprint.

In **Sign digitally → Advanced → Trusted signers → Manage…**, review or remove
trusted signers, or add a certificate file. Trust changes trigger verification
of open documents again. A self-signed certificate is not automatically trusted
by other people's computers.

Signatures made with a certificate on this computer count as valid. To treat
them like anyone else's, clear **Settings > Security > Trust my own
certificates**.

## Remove a digital signature

Select the signature in document information and use the removal dialog.
Removal restores the file revision before that signature, discarding subsequent
revisions and signatures as well. A signature that was part of the file from the
start is cleared out of it instead; a signature made with OpenPDF Studio leaves no
field behind, while a field the document already had stays empty.
Review the resulting working copy before saving.

If the digital-signing tab is disabled or a certificate is missing, see
[Troubleshooting](troubleshooting.md#digital-signatures-and-certificates).
