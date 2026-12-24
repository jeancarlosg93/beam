QT += core gui qml quick quickcontrols2 dbus network
CONFIG += c++17 release
TARGET = beam
# The one place the version is written; bin/release checks the others.
VERSION = 0.4.0
DEFINES += BEAM_VERSION=\\\"$$VERSION\\\"
TEMPLATE = app
HEADERS += src/mpris.h src/backend.h src/theme.h src/translator.h
SOURCES += src/mpris.cpp src/main.cpp src/backend.cpp src/theme.cpp src/translator.cpp
RESOURCES += src/resources.qrc

HEADERS += src/queue.h src/childprocess.h
SOURCES += src/queue.cpp

HEADERS += src/outputdriver.h src/castoutput.h src/castprep.h
SOURCES += src/castoutput.cpp src/castprep.cpp

# The controller's monitors play through libmpv, shipped with mpv itself.
CONFIG += link_pkgconfig
PKGCONFIG += mpv
HEADERS += src/mpvview.h
SOURCES += src/mpvview.cpp

# Everything a package contains. `make install INSTALL_ROOT=DIR` stages it.
isEmpty(PREFIX): PREFIX = /usr
APP_ID = io.github.jeancarlosg93.beam
target.path = $$PREFIX/bin
desktop.files = pkgbuild/beam.desktop
desktop.path = $$PREFIX/share/applications
icon.files = pkgbuild/beam.svg
icon.path = $$PREFIX/share/icons/hicolor/scalable/apps
metainfo.files = pkgbuild/$${APP_ID}.metainfo.xml
metainfo.path = $$PREFIX/share/metainfo
mime.extra = install -Dm644 $$PWD/pkgbuild/$${APP_ID}.mime.xml $(INSTALL_ROOT)$$PREFIX/share/mime/packages/$${APP_ID}.xml
mime.path = $$PREFIX/share/mime/packages
license.files = LICENSE THIRD_PARTY.md
license.path = $$PREFIX/share/licenses/beam
INSTALLS += target desktop icon metainfo mime license
