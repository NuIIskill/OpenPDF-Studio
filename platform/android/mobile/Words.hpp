#pragma once

#include <QString>

/// The few texts only the touch version has, in the languages of the desktop.
namespace Words {

enum Key { Layout, LayoutHelp, Automatic, AutomaticHelp, Phone, PhoneHelp, Desktop, DesktopHelp, Vibration,
           // What a resting finger does, the part Shift has on the desktop.
           StraightLine, DrawFrame, KeepShape, OneWay, FrameText,
           NoPrintService, Reading, ReadOnly, SelectAll,
           DefaultHow, DefaultOurs, DefaultKept, DefaultFailed, DefaultTop, DefaultBack, LastCrash, Licenses,
           NoteHow, RedactHow, KeyKept, KeyImport, KeyMissing, FieldHow, FieldPlace, ImageHow, LinkHow, SignHow,
           FontsHow, FontAdd, FontBad,
           Count };

QString get(Key key);

}
