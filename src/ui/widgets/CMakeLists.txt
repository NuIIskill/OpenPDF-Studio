target_sources(OpenPDFStudio PRIVATE
    CheckBoxStyle.cpp
    CheckBoxStyle.hpp
    ContextMenu.cpp
    ContextMenu.hpp
    CopyList.cpp
    CopyList.hpp
    Divider.cpp
    Divider.hpp
    Finger.cpp
    Finger.hpp
    IconButton.cpp
    IconButton.hpp
    IconTabBar.cpp
    IconTabBar.hpp
    PasswordDialog.cpp
    PasswordDialog.hpp
    SaveIndicator.cpp
    SaveIndicator.hpp
)

# Android has a touch layer of its own, see platform/android/mobile.
if(NOT OPENPDF_MOBILE)
    target_sources(OpenPDFStudio PRIVATE
        FingerScroll.cpp
        FingerScroll.hpp
        PickList.cpp
        PickList.hpp
    )
endif()
