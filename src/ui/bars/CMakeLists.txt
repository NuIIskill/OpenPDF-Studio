target_sources(OpenPDFStudio PRIVATE
    DocTabBar.cpp
    DocTabBar.hpp
    FormatBar.cpp
    FormatBar.hpp
    StatusBar.cpp
    StatusBar.hpp
    TopToolbar.cpp
    TopToolbar.hpp
)

# Android has a touch layer of its own, see platform/android/mobile.
if(NOT OPENPDF_MOBILE)
    target_sources(OpenPDFStudio PRIVATE
        HeldClick.cpp
        HeldClick.hpp
        HeldStep.cpp
        HeldStep.hpp
    )
endif()
