#pragma once

// Where calls live. Each call's working copy is in
// ~/.local/share/omascribe/calls/<id>/ (session.json and the audio), and its
// transcript is a Markdown file in ~/Downloads/Scribe/, the same folder the
// Scribe browser extension writes to, so agents find every call in one place.

#include <QString>

#include "transcript.h"

class Library {
public:
    explicit Library(const QString &dataDir = {}, const QString &outDir = {});

    QString callDir(const QString &id) const { return m_data + "/calls/" + id; }
    QString outDir() const { return m_out; }

    // Writes the transcript, atomically. The file name is set the first
    // time and kept, so a rename rewrites the title inside the same file
    // instead of leaving a second one behind. Returns the path.
    QString write(Session &session);

    // Finishes calls Omascribe died during (a crash, a reboot) with the turns
    // they have, and writes every finished call that has no file yet.
    // Returns how many it wrote.
    int recover();

    static Session finishOrphan(Session s);

private:
    void saveSession(const Session &s) const;

    QString m_data;
    QString m_out;
};
