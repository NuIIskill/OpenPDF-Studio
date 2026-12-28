// SPDX-License-Identifier: LicenseRef-OpenPDF-Business
#include "rich-media/engine/MediaFormat.hpp"

#include <QFile>
#include <QFileInfo>

namespace {

/// Represents one ISO base media file box.
struct Box { QByteArray type; qint64 payloadStart { 0 }; qint64 payloadEnd { 0 }; };

quint32 beU32(const uchar *p) { return (quint32(p[0]) << 24) | (quint32(p[1]) << 16)
                                     | (quint32(p[2]) << 8)  |  quint32(p[3]); }
quint64 beU64(const uchar *p) { return (quint64(beU32(p)) << 32) | beU32(p + 4); }

Box readBox(QFile &file, qint64 at, qint64 limit)
{
    Box box;
    if (at + 8 > limit || !file.seek(at)) return box;
    QByteArray header = file.read(8);
    if (header.size() != 8) return box;

    const auto *raw = reinterpret_cast<const uchar *>(header.constData());
    qint64 size = beU32(raw);
    box.type = header.mid(4, 4);
    qint64 headerSize = 8;

    if (size == 1) {
        QByteArray large = file.read(8);
        if (large.size() != 8) return {};
        size = qint64(beU64(reinterpret_cast<const uchar *>(large.constData())));
        headerSize = 16;
    } else if (size == 0) {
        size = limit - at;
    }
    if (size < headerSize || at + size > limit) return {};

    box.payloadStart = at + headerSize;
    box.payloadEnd   = at + size;
    return box;
}

Box findBox(QFile &file, const char *type, qint64 from, qint64 to)
{
    qint64 at = from;
    while (at + 8 <= to) {
        const Box box = readBox(file, at, to);
        if (box.type.isEmpty()) break;
        if (box.type == type) return box;
        at = box.payloadEnd;
    }
    return {};
}

QString codecFromSampleEntry(const QByteArray &fourcc)
{
    static const struct { const char *tag, *name; } kCodecs[] = {
        { "avc1", "h264" },  { "avc3", "h264" },  { "h264", "h264" },
        { "hvc1", "hevc" },  { "hev1", "hevc" },
        { "av01", "av1" },   { "vp09", "vp9" },   { "vp08", "vp8" },
        { "mp4v", "mpeg4" }, { "s263", "h263" },  { "jpeg", "mjpeg" },
        { "mp4a", "aac" },   { ".mp3", "mp3" },
    };
    for (const auto &c : kCodecs)
        if (fourcc == c.tag) return QLatin1String(c.name);
    return QString::fromLatin1(fourcc).trimmed();
}

void readTrack(QFile &file, const Box &trak, MediaFormat::Info *info)
{
    const Box mdia = findBox(file, "mdia", trak.payloadStart, trak.payloadEnd);
    if (mdia.type.isEmpty()) return;
    const Box minf = findBox(file, "minf", mdia.payloadStart, mdia.payloadEnd);
    if (minf.type.isEmpty()) return;

    const auto holds = [&](const char *header) {
        return !findBox(file, header, minf.payloadStart, minf.payloadEnd).type.isEmpty();
    };
    const bool video = holds("vmhd");
    QString *codec = video ? &info->videoCodec : holds("smhd") ? &info->audioCodec : nullptr;
    if (!codec || !codec->isEmpty()) return;
    const Box stbl = findBox(file, "stbl", minf.payloadStart, minf.payloadEnd);
    if (stbl.type.isEmpty()) return;
    const Box stsd = findBox(file, "stsd", stbl.payloadStart, stbl.payloadEnd);
    if (stsd.type.isEmpty()) return;

    if (!file.seek(stsd.payloadStart + 8)) return;
    const QByteArray entry = file.read(16);
    if (entry.size() < 16) return;
    *codec = codecFromSampleEntry(entry.mid(4, 4));
    if (!video) return;

    const Box tkhd = findBox(file, "tkhd", trak.payloadStart, trak.payloadEnd);
    if (!tkhd.type.isEmpty() && file.seek(tkhd.payloadEnd - 8)) {
        const QByteArray wh = file.read(8);
        if (wh.size() == 8) {
            const auto *raw = reinterpret_cast<const uchar *>(wh.constData());
            const int w = int(beU32(raw)     >> 16);
            const int h = int(beU32(raw + 4) >> 16);
            if (w > 0 && h > 0) info->size = QSize(w, h);
        }
    }
}

void readMp4(QFile &file, MediaFormat::Info *info)
{
    const qint64 end = file.size();
    info->container = QStringLiteral("mp4");
    info->readable  = true;

    const Box moov = findBox(file, "moov", 0, end);
    if (moov.type.isEmpty()) return;

    const Box mvhd = findBox(file, "mvhd", moov.payloadStart, moov.payloadEnd);
    if (!mvhd.type.isEmpty() && file.seek(mvhd.payloadStart)) {
        const QByteArray head = file.read(32);
        if (head.size() >= 32) {
            const auto *raw = reinterpret_cast<const uchar *>(head.constData());
            const quint32 timescale = raw[0] == 1 ? beU32(raw + 20) : beU32(raw + 12);
            const quint64 duration  = raw[0] == 1 ? beU64(raw + 24) : beU32(raw + 16);
            if (timescale > 0) info->durationSec = double(duration) / timescale;
        }
    }

    qint64 at = moov.payloadStart;
    while (at + 8 <= moov.payloadEnd) {
        const Box box = readBox(file, at, moov.payloadEnd);
        if (box.type.isEmpty()) break;
        if (box.type == "trak") readTrack(file, box, info);
        at = box.payloadEnd;
    }
}

// A transport stream starts every packet with 0x47; m2ts puts a time stamp before it.
bool isTransportStream(const QByteArray &head)
{
    const auto synced = [&head](int start, int packet) {
        for (int i = 0; i < 3; ++i)
            if (head.size() <= start + i * packet || head.at(start + i * packet) != 0x47)
                return false;
        return true;
    };
    return synced(0, 188) || synced(4, 192);
}

QString containerFromSignature(const QByteArray &head)
{
    if (head.size() >= 12 && head.mid(4, 4) == "ftyp") return QStringLiteral("mp4");
    if (head.startsWith(QByteArray::fromHex("1A45DFA3")))  return QStringLiteral("matroska");
    if (head.startsWith("RIFF") && head.mid(8, 4) == "AVI ") return QStringLiteral("avi");
    if (head.startsWith(QByteArray::fromHex("3026B2758E66CF11"))) return QStringLiteral("asf");
    if (head.startsWith("OggS")) return QStringLiteral("ogg");
    if (head.startsWith("FLV"))  return QStringLiteral("flv");
    if (head.startsWith(QByteArray::fromHex("000001BA"))
     || head.startsWith(QByteArray::fromHex("000001B3"))) return QStringLiteral("mpeg");
    if (isTransportStream(head)) return QStringLiteral("mpeg-ts");
    return QString();
}

}

bool MediaFormat::Info::videoIsH264() const
{
    return videoCodec == QLatin1String("h264");
}

bool MediaFormat::Info::soundIsCommon() const
{
    return audioCodec.isEmpty() || audioCodec == QLatin1String("aac")
        || audioCodec == QLatin1String("mp3");
}

bool MediaFormat::Info::playsEverywhere() const
{
    return readable && container == QLatin1String("mp4") && videoIsH264() && soundIsCommon();
}

MediaFormat::Info MediaFormat::inspect(const QString &path)
{
    Info info;
    if (path.isEmpty() || !QFileInfo::exists(path)) return info;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return info;

    const QByteArray head = file.read(512);
    const QString container = containerFromSignature(head);
    if (container.isEmpty()) return info;

    if (container == QLatin1String("mp4")) {
        readMp4(file, &info);
    } else {
        info.container = container;
        info.readable  = true;
    }
    return info;
}
