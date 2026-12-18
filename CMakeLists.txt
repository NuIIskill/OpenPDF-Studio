cmake_minimum_required(VERSION 3.20)

# The one source of the version: version.txt in the repository root (also read
# by build.sh and packaging/windows/package-win.sh).
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" OPENPDF_VERSION)
string(STRIP "${OPENPDF_VERSION}" OPENPDF_VERSION)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS version.txt)

project(OpenPDFStudio
    VERSION ${OPENPDF_VERSION}
    DESCRIPTION "OpenPDF Studio - Modern PDF Editor"
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC OFF)

find_package(Qt6 REQUIRED COMPONENTS Core Widgets Gui Network)
find_package(Qt6 OPTIONAL_COMPONENTS PrintSupport LinguistTools)
qt_standard_project_setup()

set(RESOURCES
    resources/openpdf-studio.qrc
)

# The executable starts empty; every source folder adds its own files through
# target_sources() in its CMakeLists.txt. Keeping the list next to the code
# means a new file is registered where it is created, and two branches adding
# files in different folders no longer collide in one central list.
add_executable(OpenPDFStudio
    ${RESOURCES}
)

add_subdirectory(src)

# Every build first checks that no PDF can be written past the history manager.
add_custom_target(check_write_paths
    COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckWritePaths.cmake
    COMMENT "Checking that PDF writes go through the history manager"
    VERBATIM)
add_dependencies(OpenPDFStudio check_write_paths)

target_compile_definitions(OpenPDFStudio PRIVATE
    QT_DISABLE_DEPRECATED_BEFORE=0x060000
    QT_NO_KEYWORDS
    APP_VERSION="${PROJECT_VERSION}"
)

target_include_directories(OpenPDFStudio PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(OpenPDFStudio PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
endif()

target_link_libraries(OpenPDFStudio PRIVATE
    Qt6::Core
    Qt6::Widgets
    Qt6::Gui
    # Only for the update check (app/UpdateChecker), the program's only network
    # access. Part of qtbase, hence REQUIRED and not optional.
    Qt6::Network
)

# ── PDFium ───────────────────────────────────────────────────────────────────
# Fetched by packaging/fetch-pdfium.sh (version pinned, checksum verified).
# The same engine that is inside Qt6::Pdf, here without the Qt wrapper and in
# the same version on both platforms.
#
# It is the only backend and it is required: every document function builds
# on it, so configuring stops when it is missing.
#
# PDFium_DIR is set directly and not through CMAKE_PREFIX_PATH: in a cross
# build find_package() only searches the sysroot because of
# CMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY. A <Package>_DIR set directly still
# applies.
if(NOT DEFINED PDFium_DIR)
    if(WIN32)
        set(PDFium_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pdfium/win-x64")
    else()
        set(PDFium_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pdfium/linux-x64")
    endif()
endif()
# PDFiumConfig.cmake looks for its files with find_path()/find_file(). In a
# cross build the mingw toolchain restricts both to CMAKE_FIND_ROOT_PATH
# (MODE_INCLUDE/LIBRARY = ONLY), and the project-local prefix lies outside of
# it, so nothing would be found. Set to BOTH for this one call and restored
# afterwards; the names searched for (fpdfview.h, pdfium.dll) do not exist on
# the host, so nothing wrong can be picked up.
set(_openpdf_saved_include_mode "${CMAKE_FIND_ROOT_PATH_MODE_INCLUDE}")
set(_openpdf_saved_library_mode "${CMAKE_FIND_ROOT_PATH_MODE_LIBRARY}")
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
find_package(PDFium QUIET)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE "${_openpdf_saved_include_mode}")
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY "${_openpdf_saved_library_mode}")
if(NOT PDFium_FOUND)
    message(FATAL_ERROR "PDFium is missing and the program cannot be built without it.\n"
                        "    Fix with: packaging/fetch-pdfium.sh")
endif()
message(STATUS "PDFium ${PDFium_VERSION}: backend built")
target_link_libraries(OpenPDFStudio PRIVATE pdfium)
# The library lies under third_party/ and not on the system path; without an
# RPATH the built program does not find it at startup. For delivery the
# packaging sets its own path.
if(UNIX AND NOT APPLE)
    get_filename_component(_pdfium_libdir "${PDFium_LIBRARY}" DIRECTORY)
    set_property(TARGET OpenPDFStudio APPEND PROPERTY BUILD_RPATH "${_pdfium_libdir}")
    # libpdfium.so exports the functions of its own FreeType. Loaded ahead
    # of the system's, it would also serve Qt's text drawing, from the GUI
    # thread while the worker renders with it, and the heap breaks. PDFium
    # calls its copy directly, so the system FreeType goes first for Qt.
    find_library(OPENPDF_SYSTEM_FREETYPE NAMES freetype libfreetype.so.6)
    if(OPENPDF_SYSTEM_FREETYPE)
        target_link_options(OpenPDFStudio PRIVATE "LINKER:--push-state,--no-as-needed"
                            "${OPENPDF_SYSTEM_FREETYPE}" "LINKER:--pop-state")
    endif()
endif()

if(Qt6PrintSupport_FOUND)
    target_compile_definitions(OpenPDFStudio PRIVATE HAVE_QT_PRINT)
    target_link_libraries(OpenPDFStudio PRIVATE Qt6::PrintSupport)
endif()

target_include_directories(OpenPDFStudio SYSTEM PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3rdparty
)

# PkgConfig is used as a fallback for qpdf and Tesseract on native builds only.
# Cross-compilation must not use host pkg-config: it returns Linux headers that
# conflict with the Windows sysroot (e.g. /usr/include/stdint.h vs MinGW types).
if(NOT CMAKE_CROSSCOMPILING)
    find_package(PkgConfig QUIET)
endif()

# ── qpdf: vector PDF content-stream overlay (true text replacement) ───────────
find_package(qpdf QUIET CONFIG)
if(qpdf_FOUND)
    message(STATUS "qpdf ${qpdf_VERSION}: vector PDF save enabled")
    target_compile_definitions(OpenPDFStudio PRIVATE HAVE_QPDF)
    set(OPENPDF_HAVE_QPDF TRUE)
    # qpdf::libqpdf, not "qpdf": the config export only defines the namespaced
    # target. A bare "qpdf" is just a library name to CMake and carries no
    # include paths. On Linux that goes unnoticed because the headers are under
    # /usr/include anyway; in the cross build they are missing.
    target_link_libraries(OpenPDFStudio PRIVATE qpdf::libqpdf)
elseif(PkgConfig_FOUND)
    pkg_check_modules(QPDF QUIET libqpdf)
    if(QPDF_FOUND)
        message(STATUS "qpdf (pkg-config): vector PDF save enabled")
        target_compile_definitions(OpenPDFStudio PRIVATE HAVE_QPDF)
        set(OPENPDF_HAVE_QPDF TRUE)
        target_include_directories(OpenPDFStudio PRIVATE ${QPDF_INCLUDE_DIRS})
        target_link_libraries(OpenPDFStudio PRIVATE ${QPDF_LIBRARIES})
    else()
        message(STATUS "qpdf: not found. sudo dnf install qpdf-devel for vector PDF output")
    endif()
endif()

# ── Digital signatures: engine/sign ─────────────────────────────────────────
# qpdf writes the signature as an incremental update. The certificates come
# from the platform: the Windows certificate store through CNG, elsewhere the
# PKCS#11 modules p11-kit registers. GnuTLS builds and checks the CMS; the key
# is used through p11-kit directly, because GnuTLS always logs in.
if(OPENPDF_HAVE_QPDF)
    if(WIN32)
        message(STATUS "Digital signatures: Windows certificate store")
        target_compile_definitions(OpenPDFStudio PRIVATE HAVE_DIGITAL_SIGNATURE)
        target_link_libraries(OpenPDFStudio PRIVATE crypt32 ncrypt)
    elseif(PkgConfig_FOUND)
        pkg_check_modules(GNUTLS QUIET gnutls)
        pkg_check_modules(P11KIT QUIET p11-kit-1)
        if(GNUTLS_FOUND AND P11KIT_FOUND)
            message(STATUS "Digital signatures: PKCS#11 via p11-kit ${P11KIT_VERSION}, GnuTLS ${GNUTLS_VERSION}")
            target_compile_definitions(OpenPDFStudio PRIVATE HAVE_DIGITAL_SIGNATURE)
            target_include_directories(OpenPDFStudio PRIVATE ${GNUTLS_INCLUDE_DIRS} ${P11KIT_INCLUDE_DIRS})
            target_link_libraries(OpenPDFStudio PRIVATE ${GNUTLS_LIBRARIES} ${P11KIT_LIBRARIES})
        else()
            message(STATUS "Digital signatures: off (sudo dnf install gnutls-devel p11-kit-devel)")
        endif()
    endif()
else()
    message(STATUS "Digital signatures: off, qpdf is required")
endif()

# ── Rich Media: modules/rich-media (source-available, see LICENSES/) ─────────
# Licensed separately and therefore its own directory. A checkout without
# modules/ configures and builds unchanged; only playback and embedding are
# missing then.
#
# qpdf is required: PDFium can neither read nor write the nested dictionaries
# of a RichMedia annotation, so without it the module stays out entirely.
option(OPENPDF_RICH_MEDIA "Build the rich-media module when it is present" ON)

if(OPENPDF_RICH_MEDIA AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/modules/rich-media/CMakeLists.txt")
    # Qt Multimedia is what decodes everywhere except Windows. There the
    # module brings its own engine (MFPlay, DirectShow behind it), because the
    # backend packaged for MinGW refuses files Windows itself plays, so Qt
    # Multimedia is neither needed nor linked.
    if(NOT WIN32)
        find_package(Qt6 QUIET OPTIONAL_COMPONENTS Multimedia)
        set(_openpdf_media_ok ${Qt6Multimedia_FOUND})
    else()
        set(_openpdf_media_ok TRUE)
    endif()

    # qpdf is required either way: PDFium can neither read nor write the nested
    # dictionaries of a RichMedia annotation. A build missing one of these used
    # to succeed and then behave differently from every other build, with
    # settings that quietly did nothing. Half a module is worse than none.
    if(OPENPDF_HAVE_QPDF AND _openpdf_media_ok)
        message(STATUS "Rich Media: module built")
        target_compile_definitions(OpenPDFStudio PRIVATE HAVE_RICH_MEDIA)
        target_include_directories(OpenPDFStudio PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/modules)
        if(WIN32)
            # DirectShow, with MFPlay behind it. All of it is part of Windows,
            # nothing is shipped for it. mfplay/mfplat are left out on purpose:
            # both DLLs are loaded at runtime, so that a Windows N without the
            # Media Feature Pack can still start the program.
            target_link_libraries(OpenPDFStudio PRIVATE
                mfuuid strmiids ole32 oleaut32 uuid)
        else()
            target_link_libraries(OpenPDFStudio PRIVATE Qt6::Multimedia)
        endif()
        add_subdirectory(modules/rich-media)
    else()
        set(_openpdf_missing "")
        if(NOT OPENPDF_HAVE_QPDF)
            list(APPEND _openpdf_missing "qpdf-devel")
        endif()
        if(NOT _openpdf_media_ok)
            list(APPEND _openpdf_missing "qt6-qtmultimedia-devel")
        endif()
        list(JOIN _openpdf_missing " " _openpdf_missing_line)
        message(WARNING
            "Rich Media: not built. This build can neither play nor embed "
            "media.\n"
            "    Fix with: sudo dnf install ${_openpdf_missing_line}")
    endif()
endif()

# ── OCR via Tesseract ─────────────────────────────────────────────────────────
# Optional dependency: install tesseract-devel and tesseract-langpack-deu|eng|fra,
# for Windows mingw64-tesseract. The cross build has no pkg-config (see above),
# so there the package's CMake config is used.
if(CMAKE_CROSSCOMPILING)
    find_package(Tesseract CONFIG QUIET)
elseif(PkgConfig_FOUND)
    pkg_check_modules(TESSERACT QUIET tesseract lept)
endif()
if(Tesseract_FOUND)
    message(STATUS "OCR backend: Tesseract ${Tesseract_VERSION}")
    target_compile_definitions(OpenPDFStudio PRIVATE HAVE_TESSERACT)
    target_link_libraries(OpenPDFStudio PRIVATE Tesseract::libtesseract)
elseif(TESSERACT_FOUND)
    message(STATUS "OCR backend: Tesseract ${TESSERACT_VERSION}")
    target_compile_definitions(OpenPDFStudio PRIVATE HAVE_TESSERACT)
    target_include_directories(OpenPDFStudio PRIVATE ${TESSERACT_INCLUDE_DIRS})
    target_link_libraries(OpenPDFStudio PRIVATE ${TESSERACT_LIBRARIES})
else()
    if(CMAKE_CROSSCOMPILING)
        message(STATUS "OCR backend: none  (sudo dnf install mingw64-tesseract)")
    else()
        message(STATUS "OCR backend: none  (sudo dnf install tesseract-devel tesseract-langpack-deu)")
    endif()
endif()

# ── zlib: inflate for the docx/odt/xlsx import (engine/import/ZipArchive) ────
# All are ZIP containers. Without zlib the import still opens images; docx, odt
# and xlsx report that this build cannot read them.
find_package(ZLIB QUIET)
if(ZLIB_FOUND)
    message(STATUS "Document import: zlib ${ZLIB_VERSION_STRING}, docx, odt and xlsx enabled")
    target_compile_definitions(OpenPDFStudio PRIVATE HAVE_ZLIB)
    target_link_libraries(OpenPDFStudio PRIVATE ZLIB::ZLIB)
else()
    message(WARNING
        "zlib: not found. This build cannot open docx, odt or xlsx files.\n"
        "    Fix with: sudo dnf install zlib-devel")
endif()

if(UNIX AND NOT APPLE)
    # Value is hardcoded in main.cpp to avoid CMake semicolon-as-list-separator issues.
    target_compile_definitions(OpenPDFStudio PRIVATE DEFAULT_QPA_PLATFORM)
endif()

if(WIN32)
    set_target_properties(OpenPDFStudio PROPERTIES WIN32_EXECUTABLE TRUE)
    target_link_libraries(OpenPDFStudio PRIVATE ole32 shell32 shlwapi)
    configure_file(resources/windows/openpdf-studio.rc.in
                   "${CMAKE_CURRENT_BINARY_DIR}/openpdf-studio.rc" @ONLY)
    target_sources(OpenPDFStudio PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/openpdf-studio.rc")
    # windres embeds the .ico into the .res, but CMake does not scan .rc files
    # for their includes. Without this the resource is never recompiled when
    # only the icon changes, and the exe silently keeps the previous icon.
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/openpdf-studio.rc"
        PROPERTIES OBJECT_DEPENDS
                   "${CMAKE_CURRENT_SOURCE_DIR}/resources/windows/openpdf-studio.ico")
endif()

if(MINGW)
    # MinGW <ratio>/<chrono_io.h> system headers use 'long int' (32-bit, Windows LLP64)
    # for ratio template params, but atto/femto/pico/tera/peta/exa need 64-bit values.
    # GCC reports this as [-Wnarrowing]/[-Wtemplate-body] errors in C++20. Our code is
    # fine, so suppress only these system header diagnostics.
    target_compile_options(OpenPDFStudio PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:-Wno-narrowing;-Wno-template-body>")
endif()

install(TARGETS OpenPDFStudio
    RUNTIME DESTINATION bin
)

# PDFium is shipped along: there is no system package for it, neither in Fedora
# nor in Debian. The library goes into a directory of its own and is found
# through RPATH, not in /usr/lib, where it must not collide with anything.
if(UNIX AND NOT APPLE)
    install(FILES "${PDFium_LIBRARY}"
        DESTINATION lib/openpdf-studio
    )
    set_target_properties(OpenPDFStudio PROPERTIES
        INSTALL_RPATH "$ORIGIN/../lib/openpdf-studio"
    )
endif()

install(FILES packaging/appimage/openpdf-studio.desktop
    DESTINATION share/applications
    OPTIONAL
)

# The license overview alone is not enough: it refers to LICENSES/, so that
# directory has to be shipped with it.
install(FILES LICENSE
    DESTINATION share/doc/OpenPDFStudio
)
install(DIRECTORY LICENSES
    DESTINATION share/doc/OpenPDFStudio
)

install(FILES resources/icons/openpdf-studio.png
    DESTINATION share/icons/hicolor/256x256/apps
    OPTIONAL
)

install(FILES packaging/appimage/README.md
    DESTINATION share/doc/OpenPDFStudio
    OPTIONAL
)

# ── CPack: RPM + DEB ─────────────────────────────────────────────────────────
# Built through packaging/linux/package-linux.sh (do not call cpack directly:
# the script sets prefix and output path and moves the artifacts to dist/).
if(UNIX AND NOT APPLE)
    set(CPACK_PACKAGE_NAME "openpdf-studio")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
    set(CPACK_PACKAGE_VENDOR "nullskill")
    set(CPACK_PACKAGE_CONTACT "nullskill <nullskilll@gmail.com>")
    set(CPACK_PACKAGE_DESCRIPTION
"OpenPDF Studio is a native Qt6 PDF viewer and editor: inline text editing,
page organizer, annotations, OCR and export to PDF, DOCX and image formats.")
    set(CPACK_PACKAGE_HOMEPAGE_URL "https://openpdf-studio.com")
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
    set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
    set(CPACK_PACKAGE_FILE_NAME
        "openpdf-studio-${PROJECT_VERSION}-${CMAKE_SYSTEM_PROCESSOR}")
    set(CPACK_STRIP_FILES ON)

    # ── RPM (Fedora/RHEL/openSUSE) ───────────────────────────────────────────
    # Two licenses because two parts are in the package: the Core and, when
    # built along, modules/rich-media under the Business license.
    if(TARGET OpenPDFStudio AND OPENPDF_RICH_MEDIA
       AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/modules/rich-media/CMakeLists.txt")
        set(CPACK_RPM_PACKAGE_LICENSE
            "(GPL-3.0-only OR LicenseRef-OpenPDF-Commercial) AND LicenseRef-OpenPDF-Business")
    else()
        set(CPACK_RPM_PACKAGE_LICENSE "GPL-3.0-only OR LicenseRef-OpenPDF-Commercial")
    endif()
    set(CPACK_RPM_PACKAGE_GROUP "Applications/Productivity")
    # qt6-qtmultimedia is not listed: AUTOREQ derives it from the binary's
    # link against libQt6Multimedia.so.6, and the backend plugins ship in that
    # same package. ffmpeg only converts video on insert and stays optional.
    set(CPACK_RPM_PACKAGE_SUGGESTS "ffmpeg-free")
    # The TIFF and WebP image plugins are loaded at runtime, so AUTOREQ cannot see them.
    set(CPACK_RPM_PACKAGE_REQUIRES "qt6-qtimageformats")
    set(CPACK_RPM_PACKAGE_URL "${CPACK_PACKAGE_HOMEPAGE_URL}")
    # The RPM generator does not take over CPACK_PACKAGE_DESCRIPTION by itself.
    set(CPACK_RPM_PACKAGE_DESCRIPTION "${CPACK_PACKAGE_DESCRIPTION}")
    set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
    # rpmbuild derives Requires from the ELF sonames by itself. The shipped
    # libpdfium.so must not show up there as a foreign dependency: it is in the
    # package itself and is found through RPATH. AUTOPROV OFF alone is not
    # enough for that: it only suppresses the library's Provides, while the
    # Requires derived from the binary stays and nothing can satisfy it, so dnf
    # stops with "nothing provides libpdfium.so()(64bit)". The Requires side
    # therefore has to go through the rpm filter as well. The double backslash
    # is intended: rpm's macro expander eats one level, so \\. ends up in the
    # spec as \.
    set(CPACK_RPM_PACKAGE_AUTOREQ ON)
    set(CPACK_RPM_PACKAGE_AUTOPROV OFF)
    set(CPACK_RPM_SPEC_MORE_DEFINE "%global __requires_exclude ^libpdfium\\\\.so")
    # These directories belong to filesystem/hicolor-icon-theme and are not packaged.
    set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
        /usr/share/applications
        /usr/share/icons
        /usr/share/icons/hicolor
        /usr/share/icons/hicolor/256x256
        /usr/share/icons/hicolor/256x256/apps
        /usr/share/doc
    )

    # ── DEB (Debian/Ubuntu) ──────────────────────────────────────────────────
    # dpkg-shlibdeps does not work when building on Fedora (no Debian shlib
    # database), so Depends is maintained by hand. The alternatives syntax also
    # covers the t64 renaming from Ubuntu 24.04 on.
    set(CPACK_DEBIAN_PACKAGE_SECTION "graphics")
    set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
    set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "${CPACK_PACKAGE_HOMEPAGE_URL}")
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS OFF)
    # Everything the binary links, and only that. This list stood short of
    # qpdf and Tesseract for a while: both are linked when they are found at
    # build time, so a package without them does not start, and listing them
    # as Recommends left dpkg free to leave them out. The RPM never had the
    # problem because AUTOREQ reads the sonames out of the binary.
    set(CPACK_DEBIAN_PACKAGE_DEPENDS
        "libqt6core6 | libqt6core6t64, libqt6gui6, libqt6widgets6, libqt6printsupport6, libqt6network6, libqt6multimedia6, libqpdf29 | libqpdf29t64, libgnutls30 | libgnutls30t64, libp11-kit0, libtesseract5 | libtesseract5t64, zlib1g, qt6-image-formats-plugins")
    # libqt6pdf6 is not listed: the PDF engine is PDFium and ships in the package.
    # ffmpeg only converts video while embedding it and is genuinely optional.
    set(CPACK_DEBIAN_PACKAGE_SUGGESTS "ffmpeg")

    include(CPack)
endif()

# Translation update helper. Run: cmake --build . --target update_translations
# Pre-compiled .qm files are already embedded via resources/openpdf-studio.qrc.
# This target only updates the .ts source files for translators.
if(Qt6LinguistTools_FOUND AND NOT CMAKE_CROSSCOMPILING)
    set(TS_FILES
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/openpdf_de.ts
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/openpdf_fr.ts
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/openpdf_es.ts
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/openpdf_it.ts
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/openpdf_pt.ts
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/openpdf_nl.ts
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/openpdf_pl.ts
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/openpdf_ru.ts
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/openpdf_zh.ts
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/openpdf_ja.ts
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/openpdf_ko.ts
    )
    qt_add_lupdate(OpenPDFStudio
        TS_FILES ${TS_FILES}
        LUPDATE_TARGET update_translations
        NO_GLOBAL_TARGET
    )
endif()
