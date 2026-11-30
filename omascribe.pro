QT = core network

CONFIG += c++17 release link_pkgconfig console
PKGCONFIG += webrtc-audio-processing-1
TARGET = omascribe
TEMPLATE = app

HEADERS += \
    src/audiosource.h \
    src/backend.h \
    src/callinfo.h \
    src/callwatcher.h \
    src/control.h \
    src/echocanceller.h \
    src/library.h \
    src/recorder.h \
    src/transcriber.h \
    src/transcript.h \
    src/turns.h

SOURCES += \
    src/audiosource.cpp \
    src/backend.cpp \
    src/callinfo.cpp \
    src/callwatcher.cpp \
    src/control.cpp \
    src/echocanceller.cpp \
    src/library.cpp \
    src/main.cpp \
    src/recorder.cpp \
    src/transcriber.cpp \
    src/transcript.cpp \
    src/turns.cpp
