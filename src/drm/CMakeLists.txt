# Everything that has to do with the business licence in one folder: the state
# (LicenseStore), the key check (LicenseKey), the settings page (LicensePage)
# and the two notices (LicenseNotice). As the one exception, logic and widget
# sit together here: the licensing boundary is drawn around a directory, not
# across several.
target_sources(OpenPDFStudio PRIVATE
    LicenseKey.cpp
    LicenseKey.hpp
    LicenseNotice.cpp
    LicenseNotice.hpp
    LicensePage.cpp
    LicensePage.hpp
    LicenseStore.cpp
    LicenseStore.hpp
)
