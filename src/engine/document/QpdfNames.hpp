#pragma once

#ifdef HAVE_QPDF

#include <qpdf/QPDFObjectHandle.hh>

/// Checks on qpdf name objects.
namespace QpdfNames {

inline bool nameIs(QPDFObjectHandle object, const char *name)
{
    return object.isName() && object.getName() == name;
}

}

#endif
