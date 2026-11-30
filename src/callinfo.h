#pragma once

// A name for the call, from the window it's in. PipeWire only knows the
// app ("chromium"); Hyprland knows the window title, and a Meet tab's title
// is the meeting's name ("Meet - Weekly with Dana"). A call that isn't in
// the front tab, or in a side panel, gets the app's name instead.

#include <QJsonArray>
#include <QString>

struct CallInfo {
    QString title;
    QString app;

    // From `hyprctl clients -j` and the binary that has the call.
    static CallInfo fromWindows(const QJsonArray &clients, const QString &binary);
    static CallInfo current(const QString &binary);
};
