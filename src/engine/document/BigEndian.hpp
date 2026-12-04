#pragma once

#include <QByteArray>

/// Reads and writes the big-endian integers of font tables.
namespace BigEndian {

inline quint16 u16(const QByteArray &d, qsizetype at)
{
    return at >= 0 && at + 2 <= d.size() ? quint16((quint8(d.at(at)) << 8) | quint8(d.at(at + 1))) : 0;
}

inline quint32 u32(const QByteArray &d, qsizetype at) { return (quint32(u16(d, at)) << 16) | u16(d, at + 2); }

inline void put16(QByteArray &out, quint16 v) { out.append(char(v >> 8)).append(char(v & 0xFF)); }

inline void put32(QByteArray &out, quint32 v)
{
    put16(out, quint16(v >> 16));
    put16(out, quint16(v & 0xFFFF));
}

}
