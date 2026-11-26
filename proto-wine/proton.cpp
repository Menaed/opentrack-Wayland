/* Copyright (c) 2019 Stanislaw Halik <sthalik@misaki.pl>
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 */

#ifndef OTR_WINE_NO_WRAPPER

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QtGlobal>

#include "proton.h"

static const char* steam_roots[] = {
    "/.steam/steam",
    "/.local/share/Steam",
    "/.steam/debian-installation",
    "/.var/app/com.valvesoftware.Steam/.local/share/Steam",
    "/.var/app/com.valvesoftware.Steam/data/Steam",
};

static const char* runtime_paths[] = {
    "/.local/share/Steam/ubuntu12_32/steam-runtime",
    "/.steam/ubuntu12_32/steam-runtime",
    "/.steam/debian-installation/ubuntu12_32/steam-runtime",
};


std::tuple<QProcessEnvironment, QString, bool> make_steam_environ(const QString& proton_dist_path)
{
    using ret = std::tuple<QProcessEnvironment, QString, bool>;
    auto env = QProcessEnvironment::systemEnvironment();
    QString error = "";
    QString home = qgetenv("HOME");
    QString runtime_path;

    auto expand = [&](QString x) {
                      x.replace("HOME", home);
                      x.replace("PROTON_DIST_PATH", proton_dist_path);
                      x.replace("RUNTIME_PATH", runtime_path);
                      return x;
                  };

    for (const char* path : runtime_paths) {
        QDir dir(QDir::homePath() + path);
        if (dir.exists())
            runtime_path = dir.absolutePath();
    }

    if (runtime_path.isEmpty())
        error = QString("Couldn't find a Steam runtime.");

    QString path = expand(
        ":PROTON_DIST_PATH/bin"
    );
    path += ':'; path += qgetenv("PATH");
    env.insert("PATH", path);

    QString library_path = expand(
        ":PROTON_DIST_PATH/lib"
        ":PROTON_DIST_PATH/lib64"
        ":RUNTIME_PATH/pinned_libs_32"
        ":RUNTIME_PATH/pinned_libs_64"
        ":RUNTIME_PATH/i386/lib/i386-linux-gnu"
        ":RUNTIME_PATH/i386/lib"
        ":RUNTIME_PATH/i386/usr/lib/i386-linux-gnu"
        ":RUNTIME_PATH/i386/usr/lib"
        ":RUNTIME_PATH/amd64/lib/x86_64-linux-gnu"
        ":RUNTIME_PATH/amd64/lib"
        ":RUNTIME_PATH/amd64/usr/lib/x86_64-linux-gnu"
        ":RUNTIME_PATH/amd64/usr/lib"
    );
    library_path += ':'; library_path += qgetenv("LD_LIBRARY_PATH");
    env.insert("LD_LIBRARY_PATH", library_path);

    return ret(env, error, error.isEmpty());
}


// A quoted token followed by another quoted token is a key/value pair; braces
// reset the pairing. Only absolute paths stored under a "path" key (current
// Steam) or a numeric key (pre-2021 Steam) are library folders.
//
// This is deliberately not a regex over the whole file: scanning for
// "key"\s+"value" also matches a pair's *value* as the next pair's key, and
// then the real entries after it are swallowed. Verified against both formats.
static void collect_library_roots(const QString& text, QStringList& roots)
{
    bool want_value = false;
    QString pending;
    const int n = static_cast<int>(text.size());

    for (int i = 0; i < n; ) {
        const QChar c = text.at(i);
        if (c == QLatin1Char('{') || c == QLatin1Char('}')) {
            want_value = false;
            ++i;
            continue;
        }
        if (c != QLatin1Char('"')) {
            ++i;
            continue;
        }

        QString token;
        ++i;
        while (i < n) {
            const QChar d = text.at(i);
            if (d == QLatin1Char('\\') && i + 1 < n) {
                token += text.at(i + 1);
                i += 2;
                continue;
            }
            if (d == QLatin1Char('"'))
                break;
            token += d;
            ++i;
        }
        if (i < n)
            ++i;                        // closing quote

        if (!want_value) {
            pending = token;
            want_value = true;
            continue;
        }

        want_value = false;

        bool number_key = !pending.isEmpty();
        for (const QChar ch : pending)
            if (ch < QLatin1Char('0') || ch > QLatin1Char('9')) {
                number_key = false;
                break;
            }

        const bool path_key =
            pending.compare(QStringLiteral("path"), Qt::CaseInsensitive) == 0;

        if (!path_key && !number_key)
            continue;
        if (!token.startsWith(QLatin1Char('/')))
            continue;

        const QString dir = QDir::cleanPath(token);
        if (!roots.contains(dir))
            roots << dir;
    }
}

// Additional library folders are listed by the Steam install they belong to.
// A game kept on a second drive has its compatdata prefix under that library,
// so searching only the install directory reports a prefix that exists as
// missing.
static void add_library_roots(const QString& steam_root, QStringList& roots)
{
    QFile file(steam_root + QStringLiteral("/steamapps/libraryfolders.vdf"));
    if (!file.open(QIODevice::ReadOnly))
        return;
    collect_library_roots(QString::fromUtf8(file.readAll()), roots);
}

std::tuple<QString, QString, bool> make_wineprefix(long long appid)
{
    using ret = std::tuple<QString, QString, bool>;

    QStringList roots;
    for (const char* path : steam_roots) {
        const QString dir = QDir::homePath() + QLatin1String(path);
        if (!QDir(dir).exists())
            continue;
        // ~/.steam/steam is usually a symlink into ~/.local/share/Steam, so
        // compare resolved paths or the same install is scanned twice
        const QString canonical = QFileInfo(dir).canonicalFilePath();
        const QString key = canonical.isEmpty() ? dir : canonical;
        if (!roots.contains(key))
            roots << key;
    }

    // iterate over a copy: the helper appends to `roots`
    const QStringList installs = roots;
    for (const QString& root : installs)
        add_library_roots(root, roots);

    for (const QString& root : roots) {
        const QDir dir(root
                       + QStringLiteral("/steamapps/compatdata/%1/pfx").arg(appid));
        if (dir.exists())
            return ret(dir.absolutePath(), QString(), true);
    }

    return ret(QString(),
               QStringLiteral("Couldn't find a Wineprefix for AppId %1. "
                              "Searched %2 Steam library folder(s).")
                   .arg(appid)
                   .arg(static_cast<int>(roots.size())),
               false);
}

#endif
