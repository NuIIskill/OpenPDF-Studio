target_sources(OpenPDFStudio PRIVATE
    EditController.cpp
    EditController_Open.cpp
    EditController_Clipboard.cpp
    EditController_Format.cpp
    EditController_Frame.cpp
    EditController_Layers.cpp
    EditController.hpp
    EditCallout.cpp
    EditCallout.hpp
    EditOpen.hpp
    EditNotice.cpp
    EditNotice.hpp
    EditOpener.cpp
    EditOpener_Frame.cpp
    EditOpener.hpp
    EditOpener_Scan.cpp
    EditOpener_ScanPlace.cpp
    EditOpener_ScanRows.cpp
    InlineEditor.cpp
    InlineEditor_Clipboard.cpp
    InlineEditor_Look.cpp
    InlineEditor.hpp
    ScanCleanup.cpp
    ScanCleanup.hpp
    TextBoxFrame.cpp
    TextBoxFrame.hpp
    TextLayers.cpp
    TextLayers.hpp
    TextToolInput.cpp
    TextToolInput.hpp
    TurnedFrame.cpp
    TurnedFrame.hpp
)

# Android has a touch layer of its own, see platform/android/mobile.
if(NOT OPENPDF_MOBILE)
    target_sources(OpenPDFStudio PRIVATE
        BoxGrip.cpp
        BoxGrip.hpp
        TextTouch.cpp
        TextTouch.hpp
    )
endif()
