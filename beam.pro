QT += core gui qml quick quickcontrols2 dbus network
CONFIG += c++17 release
TARGET = beam
TEMPLATE = app
HEADERS += src/mpris.h src/backend.h src/theme.h src/translator.h
SOURCES += src/mpris.cpp src/main.cpp src/backend.cpp src/theme.cpp src/translator.cpp
RESOURCES += src/resources.qrc

HEADERS += src/queue.h
SOURCES += src/queue.cpp

HEADERS += src/outputdriver.h src/castoutput.h src/castprep.h
SOURCES += src/castoutput.cpp src/castprep.cpp

# The controller's monitors play through libmpv, shipped with mpv itself.
CONFIG += link_pkgconfig
PKGCONFIG += mpv
HEADERS += src/mpvview.h
SOURCES += src/mpvview.cpp
