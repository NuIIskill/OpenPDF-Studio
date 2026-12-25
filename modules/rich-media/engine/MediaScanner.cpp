// SPDX-License-Identifier: LicenseRef-OpenPDF-Business
#include "rich-media/engine/MediaScanner.hpp"

#ifdef HAVE_QPDF
#  include "rich-media/engine/MediaPageSpace.hpp"

#  include "app/PdfPwStore.hpp"

#  include <qpdf/QPDF.hh>
#  include <qpdf/QPDFNameTreeObjectHelper.hh>
#  include <qpdf/QPDFObjectHandle.hh>
#  include <qpdf/QPDFPageDocumentHelper.hh>
#  include <qpdf/QPDFPageObjectHelper.hh>

#  include <QDebug>
#  include <QFileInfo>
#  include <QStringList>
#  include <QUrl>

#  include <algorithm>
#  include <optional>
#  include <string>
#  include <vector>
#endif

bool MediaScanner::available()
{
#ifdef HAVE_QPDF
    return true;
#else
    return false;
#endif
}

#ifdef HAVE_QPDF

namespace {

QString nameOf(QPDFObjectHandle oh, const char *key)
{
    QPDFObjectHandle v = oh.getKey(key);
    return v.isName() ? QString::fromStdString(v.getName()) : QString();
}

QString stringOf(QPDFObjectHandle oh, const char *key)
{
    QPDFObjectHandle v = oh.getKey(key);
    return v.isString() ? QString::fromStdString(v.getUTF8Value()) : QString();
}

QPDFObjectHandle embeddedStream(QPDFObjectHandle filespec)
{
    if (!filespec.isDictionary()) return QPDFObjectHandle::newNull();
    QPDFObjectHandle ef = filespec.getKey("/EF");
    if (!ef.isDictionary()) return QPDFObjectHandle::newNull();
    for (const char *key : { "/F", "/UF", "/DOS", "/Mac", "/Unix" }) {
        QPDFObjectHandle stream = ef.getKey(key);
        if (stream.isStream()) return stream;
    }
    return QPDFObjectHandle::newNull();
}

QString filespecName(QPDFObjectHandle filespec)
{
    if (!filespec.isDictionary()) return QString();
    const QString uf = stringOf(filespec, "/UF");
    return uf.isEmpty() ? stringOf(filespec, "/F") : uf;
}

QString mimeFromStream(QPDFObjectHandle stream)
{
    if (!stream.isStream()) return QString();
    QString sub = nameOf(stream.getDict(), "/Subtype");
    if (sub.startsWith(QLatin1Char('/'))) sub.remove(0, 1);
    return sub;
}

QString mimeFromName(const QString &fileName)
{
    static const struct { const char *ext, *mime; } kTypes[] = {
        { "mp4",  "video/mp4" },        { "m4v",  "video/mp4" },
        { "mov",  "video/quicktime" },  { "webm", "video/webm" },
        { "mkv",  "video/x-matroska" }, { "avi",  "video/x-msvideo" },
        { "flv",  "video/x-flv" },      { "f4v",  "video/mp4" },
        { "mp3",  "audio/mpeg" },       { "m4a",  "audio/mp4" },
        { "wav",  "audio/wav" },        { "ogg",  "audio/ogg" },
    };
    const QString ext = QFileInfo(fileName).suffix().toLower();
    for (const auto &t : kTypes)
        if (ext == QLatin1String(t.ext)) return QLatin1String(t.mime);
    return QString();
}

qint64 declaredSize(QPDFObjectHandle stream)
{
    if (!stream.isStream()) return 0;
    QPDFObjectHandle params = stream.getDict().getKey("/Params");
    if (!params.isDictionary()) return 0;
    QPDFObjectHandle size = params.getKey("/Size");
    return size.isInteger() ? static_cast<qint64>(size.getIntValue()) : 0;
}

QString instanceVariable(QPDFObjectHandle instance, QLatin1String name)
{
    QPDFObjectHandle params = instance.getKey("/Params");
    if (!params.isDictionary()) return QString();
    const QString flashVars = stringOf(params, "/FlashVars");
    for (const QString &part : flashVars.split(QLatin1Char('&')))
        if (part.startsWith(name + QLatin1Char('=')))
            return QUrl::fromPercentEncoding(part.mid(name.size() + 1).toUtf8());
    return QString();
}

bool isMedia(QPDFObjectHandle filespec)
{
    const QString mime = mimeFromStream(embeddedStream(filespec));
    return mime.startsWith(QLatin1String("video/")) || mime.startsWith(QLatin1String("audio/"))
        || !mimeFromName(filespecName(filespec)).isEmpty();
}

// A Flash player or a 3D model, neither of which plays as a medium.
bool isPlayerOrModel(QPDFObjectHandle filespec)
{
    static const QStringList kSuffixes { QStringLiteral("swf"), QStringLiteral("u3d"),
                                         QStringLiteral("prc") };
    return kSuffixes.contains(QFileInfo(filespecName(filespec)).suffix().toLower());
}

QPDFObjectHandle richMediaAsset(QPDFObjectHandle annot, QPDF &pdf)
{
    QPDFObjectHandle content = annot.getKey("/RichMediaContent");
    if (!content.isDictionary()) return QPDFObjectHandle::newNull();

    std::vector<QPDFObjectHandle> files;
    QString source;
    const auto add = [&files](QPDFObjectHandle file) {
        if (!embeddedStream(file).isNull()) files.push_back(file);
    };

    QPDFObjectHandle configs = content.getKey("/Configurations");
    for (int i = 0; configs.isArray() && i < configs.getArrayNItems(); ++i) {
        QPDFObjectHandle cfg = configs.getArrayItem(i);
        if (!cfg.isDictionary()) continue;
        QPDFObjectHandle instances = cfg.getKey("/Instances");
        for (int j = 0; instances.isArray() && j < instances.getArrayNItems(); ++j) {
            QPDFObjectHandle inst = instances.getArrayItem(j);
            if (!inst.isDictionary()) continue;
            add(inst.getKey("/Asset"));
            if (source.isEmpty()) source = instanceVariable(inst, QLatin1String("source"));
        }
    }

    QPDFObjectHandle assets = content.getKey("/Assets");
    if (assets.isDictionary()) {
        try {
            QPDFNameTreeObjectHelper tree(assets, pdf,  false);
            for (auto it = tree.begin(); it != tree.end(); ++it) add(it->second);
        } catch (const std::exception &) {

        }
    }

    const auto first = [&files](const auto &fits) {
        const auto it = std::find_if(files.begin(), files.end(), fits);
        return it == files.end() ? QPDFObjectHandle::newNull() : *it;
    };
    QPDFObjectHandle found = first([&source](QPDFObjectHandle file) {
        return isMedia(file) && filespecName(file) == source; });
    if (found.isNull()) found = first(isMedia);
    if (found.isNull()) found = first([](QPDFObjectHandle file) { return !isPlayerOrModel(file); });
    return found;
}

void readRichMediaOptions(QPDFObjectHandle annot, MediaAsset *asset)
{
    QPDFObjectHandle settings = annot.getKey("/RichMediaSettings");
    if (!settings.isDictionary()) return;
    QPDFObjectHandle activation = settings.getKey("/Activation");
    if (!activation.isDictionary()) return;

    asset->activateOnPageOpen = nameOf(activation, "/Condition") == QLatin1String("/PO");
    QPDFObjectHandle presentation = activation.getKey("/Presentation");
    if (presentation.isDictionary()) {
        asset->floating = nameOf(presentation, "/Style") == QLatin1String("/Windowed");
        QPDFObjectHandle toolbar = presentation.getKey("/Toolbar");
        if (toolbar.isBool()) asset->showControls = toolbar.getBoolValue();
    }

    QPDFObjectHandle content = annot.getKey("/RichMediaContent");
    if (!content.isDictionary()) return;
    QPDFObjectHandle configs = content.getKey("/Configurations");
    if (!configs.isArray() || configs.getArrayNItems() == 0) return;
    QPDFObjectHandle config = configs.getArrayItem(0);
    if (!config.isDictionary()) return;
    QPDFObjectHandle instances = config.getKey("/Instances");
    if (!instances.isArray() || instances.getArrayNItems() == 0) return;
    QPDFObjectHandle instance = instances.getArrayItem(0);
    if (!instance.isDictionary()) return;
    QPDFObjectHandle params = instance.getKey("/Params");
    if (!params.isDictionary()) return;
    const QString flashVars = stringOf(params, "/FlashVars");
    for (const QString &part : flashVars.split(QLatin1Char('&'))) {
        if (part == QLatin1String("loop=true")) asset->loop = true;
        if (part == QLatin1String("autoPlay=true")) asset->autoPlay = true;
        if (part.startsWith(QLatin1String("volume=")))
            asset->muted = part.mid(7).toDouble() <= 0.0;
    }
}

/// The clip a screen annotation plays, and whether its page starts it.
struct ScreenClip
{
    QPDFObjectHandle filespec { QPDFObjectHandle::newNull() };
    QPDFObjectHandle stream   { QPDFObjectHandle::newNull() };
    QString          mime;

    bool isEmpty() const { return filespec.isNull() && stream.isNull(); }
};

constexpr int kMaxNesting = 8;

ScreenClip clipOfRendition(QPDFObjectHandle rendition, int depth = 0)
{
    ScreenClip found;
    if (!rendition.isDictionary() || depth > kMaxNesting) return found;

    // A selector lists the renditions to choose from.
    QPDFObjectHandle choices = rendition.getKey("/R");
    for (int i = 0; choices.isArray() && i < choices.getArrayNItems(); ++i) {
        const ScreenClip clip = clipOfRendition(choices.getArrayItem(i), depth + 1);
        if (!clip.stream.isNull() || !embeddedStream(clip.filespec).isNull()) return clip;
        if (found.isEmpty()) found = clip;
    }
    if (!found.isEmpty()) return found;

    QPDFObjectHandle clip = rendition.getKey("/C");
    // A clip section names the clip it is cut from.
    for (int i = 0; i < kMaxNesting && clip.isDictionary()
                    && nameOf(clip, "/S") == QLatin1String("/MCS"); ++i)
        clip = clip.getKey("/D");
    if (!clip.isDictionary()) return found;

    found.mime = stringOf(clip, "/CT");
    QPDFObjectHandle data = clip.getKey("/D");
    if (data.isStream())                              found.stream   = data;
    else if (data.isDictionary() || data.isString())  found.filespec = data;
    return found;
}

ScreenClip clipOfAction(QPDFObjectHandle action, int depth = 0)
{
    ScreenClip found;
    if (!action.isDictionary() || depth > kMaxNesting) return found;
    if (nameOf(action, "/S") == QLatin1String("/Rendition"))
        found = clipOfRendition(action.getKey("/R"));

    QPDFObjectHandle next = action.getKey("/Next");
    if (found.isEmpty() && next.isDictionary()) found = clipOfAction(next, depth + 1);
    for (int i = 0; found.isEmpty() && next.isArray() && i < next.getArrayNItems(); ++i)
        found = clipOfAction(next.getArrayItem(i), depth + 1);
    return found;
}

ScreenClip screenClip(QPDFObjectHandle annot, bool *startsWithPage)
{
    ScreenClip found = clipOfAction(annot.getKey("/A"));
    QPDFObjectHandle triggers = annot.getKey("/AA");
    if (!triggers.isDictionary()) return found;

    for (const char *key : { "/PO", "/PV", "/U", "/D", "/E", "/Fo", "/X", "/Bl", "/PC", "/PI" }) {
        QPDFObjectHandle action = triggers.getKey(key);
        const ScreenClip clip = clipOfAction(action);
        if (clip.isEmpty()) continue;
        if (found.isEmpty()) found = clip;
        QPDFObjectHandle operation = action.getKey("/OP");
        const bool plays = !operation.isInteger() || operation.getIntValue() == 0
                        || operation.getIntValue() == 4;
        if (plays && (key == QLatin1String("/PO") || key == QLatin1String("/PV")))
            *startsWithPage = true;
    }
    return found;
}

QRectF boundsOf(QPDFObjectHandle rect, const QTransform &pageSpace)
{
    if (!rect.isRectangle()) return {};
    const auto r = rect.getArrayAsRectangle();
    return pageSpace.mapRect(QRectF(QPointF(r.llx, r.lly), QPointF(r.urx, r.ury)).normalized());
}

bool hasPicture(QPDFObjectHandle annot)
{
    QPDFObjectHandle appearance = annot.getKey("/AP");
    return appearance.isDictionary() && appearance.getKey("/N").isStream();
}

}

QList<MediaAsset> MediaScanner::scan(const QString &pdfPath)
{
    QList<MediaAsset> found;
    if (pdfPath.isEmpty() || !QFileInfo::exists(pdfPath)) return found;

    try {
        QPDF pdf;
        const std::string pw = PdfPwStore::forQpdf(pdfPath);
        pdf.processFile(pdfPath.toLocal8Bit().constData(),
                        pw.empty() ? nullptr : pw.c_str());

        QPDFPageDocumentHelper docPages(pdf);
        std::vector<QPDFPageObjectHelper> pages = docPages.getAllPages();

        for (size_t index = 0; index < pages.size(); ++index) {
            QPDFPageObjectHelper &page = pages[index];
            const std::optional<QTransform> pageSpace = MediaPageSpace::fromUserSpace(page);
            if (!pageSpace) continue;

            QPDFObjectHandle annots = page.getObjectHandle().getKey("/Annots");
            if (!annots.isArray()) continue;

            for (int a = 0; a < annots.getArrayNItems(); ++a) {
                QPDFObjectHandle annot = annots.getArrayItem(a);
                if (!annot.isDictionary()) continue;
                const QString subtype = nameOf(annot, "/Subtype");

                MediaAsset asset;
                QPDFObjectHandle filespec = QPDFObjectHandle::newNull();
                QPDFObjectHandle stream   = QPDFObjectHandle::newNull();

                if (subtype == QLatin1String("/RichMedia")) {
                    asset.kind = MediaAsset::Kind::RichMedia;
                    filespec   = richMediaAsset(annot, pdf);
                    if (filespec.isNull()) continue;
                    stream     = embeddedStream(filespec);
                    readRichMediaOptions(annot, &asset);
                } else if (subtype == QLatin1String("/Screen")) {
                    asset.kind = MediaAsset::Kind::Screen;
                    const ScreenClip clip = screenClip(annot, &asset.activateOnPageOpen);
                    if (clip.isEmpty()) continue;
                    filespec       = clip.filespec;
                    stream         = clip.stream.isNull() ? embeddedStream(filespec) : clip.stream;
                    asset.mimeType = clip.mime;
                    if (filespec.isString())
                        asset.name = QString::fromStdString(filespec.getUTF8Value());
                } else if (subtype == QLatin1String("/Movie")) {
                    asset.kind = MediaAsset::Kind::Movie;
                    QPDFObjectHandle movie = annot.getKey("/Movie");
                    if (movie.isDictionary()) {
                        filespec = movie.getKey("/F");
                        stream   = embeddedStream(filespec);

                        if (filespec.isString())
                            asset.name = QString::fromStdString(filespec.getUTF8Value());
                    }
                } else {
                    continue;
                }

                asset.page      = static_cast<int>(index);
                asset.hasPoster = hasPicture(annot);
                asset.bounds    = boundsOf(annot.getKey("/Rect"), *pageSpace);
                if (!asset.isValid()) continue;

                if (asset.name.isEmpty()) asset.name = filespecName(filespec);
                if (asset.name.isEmpty())
                    asset.name = QStringLiteral("media-%1").arg(index + 1);

                if (stream.isStream()) {
                    const QPDFObjGen og = stream.getObjGen();
                    asset.streamObject     = og.getObj();
                    asset.streamGeneration = og.getGen();
                    asset.size             = declaredSize(stream);
                    if (asset.mimeType.isEmpty()) asset.mimeType = mimeFromStream(stream);
                }
                if (asset.mimeType.isEmpty()) asset.mimeType = mimeFromName(asset.name);

                if (annot.isIndirect()) {
                    const QPDFObjGen og = annot.getObjGen();
                    asset.annotObject     = og.getObj();
                    asset.annotGeneration = og.getGen();
                }

                found.append(asset);
            }
        }
    } catch (const std::exception &e) {
        qWarning() << "[rich-media] scan of" << pdfPath << "failed:" << e.what();
        return {};
    }

    return found;
}

#else

QList<MediaAsset> MediaScanner::scan(const QString &)
{
    return {};
}

#endif
