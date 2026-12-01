#include "library.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>

Library::Library(const QString &dataDir, const QString &outDir)
    : m_data(!dataDir.isEmpty() ? dataDir
                                : QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/omascribe"),
      m_out(!outDir.isEmpty() ? outDir
                              : QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + "/Omascribe") {}

QString Library::write(Session &session) {
    QDir().mkpath(m_out);
    if (session.fileName.isEmpty()) {
        session.fileName = Transcript::fileName(session);
        // Two calls in the same minute with the same title get their own files.
        for (int n = 2; QFile::exists(m_out + "/" + session.fileName); n++)
            session.fileName = Transcript::fileName(session).chopped(3) + QString(" (%1).md").arg(n);
        saveSession(session);
    }
    const QString path = m_out + "/" + session.fileName;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return {};
    file.write(Transcript::markdown(session).toUtf8());
    return file.commit() ? path : QString();
}

void Library::saveSession(const Session &s) const {
    QDir().mkpath(callDir(s.id));
    QSaveFile file(callDir(s.id) + "/session.json");
    if (!file.open(QIODevice::WriteOnly)) return;
    file.write(QJsonDocument(s.toJson()).toJson(QJsonDocument::Compact));
    file.commit();
}

// A session that says it's recording with nothing recording it: end it with
// the finished turns, and the end of the last one as its duration.
Session Library::finishOrphan(Session s) {
    const auto before = s.turns.size();
    s.turns.removeIf([](const Turn &t) { return !t.isFinal; });
    s.missingTurns += int(before - s.turns.size());
    if (s.duration <= 0)
        for (const auto &t : s.turns) s.duration = std::max(s.duration, t.end);
    s.recording = false;
    return s;
}

int Library::recover() {
    int written = 0;
    const QDir calls(m_data + "/calls");
    for (const auto &id : calls.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile file(calls.filePath(id) + "/session.json");
        if (!file.open(QIODevice::ReadOnly)) continue;
        Session s = Session::fromJson(QJsonDocument::fromJson(file.readAll()).object());
        file.close();
        if (s.id.isEmpty()) continue;
        const bool orphan = s.recording;
        if (orphan) s = finishOrphan(s);
        if (orphan || s.fileName.isEmpty()) {
            saveSession(s);
            if (!write(s).isEmpty()) written++;
        }
    }
    return written;
}
