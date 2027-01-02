cmake_minimum_required(VERSION 3.22)

# The app itself is the desktop's code two folders up, this adds only what a phone needs.
cmake_path(SET DESKTOP NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}/../..")
file(READ "${DESKTOP}/version.txt" OPENPDF_VERSION)
string(STRIP "${OPENPDF_VERSION}" OPENPDF_VERSION)

project(OpenPDFStudioAndroid VERSION ${OPENPDF_VERSION} LANGUAGES C CXX)

# Previews of a version count 1 to 98, the version itself is 99, so it installs over them.
set(OPENPDF_PREVIEW 0 CACHE STRING "Preview number, 0 for a release")
set(OPENPDF_VERSION_NAME ${PROJECT_VERSION})
set(step 99)
if(OPENPDF_PREVIEW GREATER 0)
    string(APPEND OPENPDF_VERSION_NAME "-preview.${OPENPDF_PREVIEW}")
    set(step ${OPENPDF_PREVIEW})
endif()
math(EXPR OPENPDF_VERSION_CODE
    "((${PROJECT_VERSION_MAJOR} * 100 + ${PROJECT_VERSION_MINOR}) * 100 + ${PROJECT_VERSION_PATCH}) * 100 + ${step}")

# The license screen links the source of exactly this build. Only Notices.cpp sees it.
execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY "${DESKTOP}"
    OUTPUT_VARIABLE OPENPDF_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/BuildCommit.hpp"
    CONTENT "#pragma once\n#define BUILD_COMMIT \"${OPENPDF_COMMIT}\"\n")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network PrintSupport)
qt_standard_project_setup()

qt_add_executable(OpenPDFStudio MANUAL_FINALIZATION
    ${DESKTOP}/resources/openpdf-studio.qrc
    resources/fonts.qrc
    resources/icons.qrc
    resources/licenses.qrc
)
set(OPENPDF_MOBILE ON)
add_subdirectory(${DESKTOP}/src desktop-src)
add_subdirectory(mobile)

target_compile_definitions(OpenPDFStudio PRIVATE
    OPENPDF_MOBILE
    QT_DISABLE_DEPRECATED_BEFORE=0x060000
    QT_NO_KEYWORDS
    APP_VERSION="${OPENPDF_VERSION_NAME}"
    HAVE_QT_PRINT
)
target_include_directories(OpenPDFStudio PRIVATE ${DESKTOP}/src ${CMAKE_CURRENT_SOURCE_DIR}/mobile ${CMAKE_CURRENT_BINARY_DIR})
target_include_directories(OpenPDFStudio SYSTEM PRIVATE ${DESKTOP}/src/3rdparty)
target_compile_options(OpenPDFStudio PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
target_link_libraries(OpenPDFStudio PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::PrintSupport)

# PDFium and zlib lie outside the NDK's sysroot, where find_* would not look.
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
find_package(PDFium REQUIRED)
target_link_libraries(OpenPDFStudio PRIVATE pdfium)
find_package(ZLIB REQUIRED)
target_compile_definitions(OpenPDFStudio PRIVATE HAVE_ZLIB)
target_link_libraries(OpenPDFStudio PRIVATE ZLIB::ZLIB)

# Protection, bookmarks, form fields and PDF/A: built by scripts/build-qpdf.sh.
if(ANDROID)
    find_package(qpdf CONFIG REQUIRED)
    target_link_libraries(OpenPDFStudio PRIVATE qpdf::libqpdf)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(QPDF REQUIRED IMPORTED_TARGET libqpdf)
    target_link_libraries(OpenPDFStudio PRIVATE PkgConfig::QPDF)
endif()
target_compile_definitions(OpenPDFStudio PRIVATE HAVE_QPDF)

# Digital signatures: Android's keystore, on the host the desktop's own provider.
if(ANDROID)
    target_compile_definitions(OpenPDFStudio PRIVATE HAVE_DIGITAL_SIGNATURE)
else()
    pkg_check_modules(SIGNING IMPORTED_TARGET gnutls p11-kit-1)
    if(SIGNING_FOUND)
        target_link_libraries(OpenPDFStudio PRIVATE PkgConfig::SIGNING)
        target_compile_definitions(OpenPDFStudio PRIVATE HAVE_DIGITAL_SIGNATURE)
    endif()
endif()

# Text recognition: built by scripts/build-ocr.sh, on the host the system's own.
if(ANDROID)
    find_package(Leptonica CONFIG REQUIRED)
    find_package(Tesseract CONFIG REQUIRED)
    target_include_directories(OpenPDFStudio SYSTEM PRIVATE ${Tesseract_INCLUDE_DIRS})
    target_link_libraries(OpenPDFStudio PRIVATE Tesseract::libtesseract)
    target_compile_definitions(OpenPDFStudio PRIVATE HAVE_TESSERACT)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(TESSERACT IMPORTED_TARGET tesseract lept)
    if(TESSERACT_FOUND)
        target_link_libraries(OpenPDFStudio PRIVATE PkgConfig::TESSERACT)
        target_compile_definitions(OpenPDFStudio PRIVATE HAVE_TESSERACT)
    endif()
endif()

if(ANDROID)
    # PDFium gives out an unwinder of its own. An exception passed on to that one ends the app.
    target_link_options(OpenPDFStudio PRIVATE -l:libunwind.a)
    # Changing the size of a point while running has no public way.
    find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
    target_link_libraries(OpenPDFStudio PRIVATE Qt6::GuiPrivate)
    set_target_properties(OpenPDFStudio PROPERTIES
        QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android"
        QT_ANDROID_PACKAGE_NAME "com.openpdfstudio.android"
        QT_ANDROID_APP_NAME "OpenPDF Studio"
        QT_ANDROID_VERSION_NAME "${OPENPDF_VERSION_NAME}"
        QT_ANDROID_VERSION_CODE ${OPENPDF_VERSION_CODE}
        QT_ANDROID_TARGET_SDK_VERSION 36
        QT_ANDROID_MIN_SDK_VERSION 28
        # Compressed libraries: about half the size to send around.
        QT_ANDROID_LEGACY_PACKAGING ON
        QT_ANDROID_EXTRA_LIBS "${PDFium_LIBRARY}"
    )
endif()

qt_finalize_executable(OpenPDFStudio)
