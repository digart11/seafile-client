#ifndef SEAFILE_SYNC_PATHS_H
#define SEAFILE_SYNC_PATHS_H

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

namespace SyncPaths {

// Resolve aliases even when the final directory has yet to be created.
QString resolved(const QString& path);

inline bool contains(QString parent, const QString& child)
{
    if (parent.isEmpty() || child.isEmpty())
        return false;
#ifdef Q_OS_WIN
    constexpr auto comparison = Qt::CaseInsensitive;
#else
    constexpr auto comparison = Qt::CaseSensitive;
#endif
    if (parent.compare(child, comparison) == 0)
        return true;
    if (!parent.endsWith('/'))
        parent += '/';
    return child.startsWith(parent, comparison);
}

inline bool same(const QString& left, const QString& right)
{
    return contains(left, right) && contains(right, left);
}

inline bool overlaps(const QString& left, const QString& right)
{
    return contains(left, right) || contains(right, left);
}

inline bool validFolderName(const QString& name)
{
    if (name.isEmpty() || name == "." || name == ".." || name.contains('/') || name.contains(QChar::Null))
        return false;
#ifdef Q_OS_WIN
    static const QRegularExpression invalid(QStringLiteral(R"([<>:"\\|?*\x00-\x1f]|[. ]$)"));
    static const QRegularExpression reserved(
        QStringLiteral(R"(^(CON|PRN|AUX|NUL|CONIN\$|CONOUT\$|COM[0-9¹²³]|LPT[0-9¹²³]) *(\.|$))"),
        QRegularExpression::CaseInsensitiveOption);
    return !invalid.match(name).hasMatch() && !reserved.match(name).hasMatch();
#else
    return true;
#endif
}

inline bool occupied(const QString& path)
{
    const QFileInfo info(path);
    return info.exists() || info.isSymLink()
#if QT_VERSION >= QT_VERSION_CHECK(6, 2, 0)
        || info.isJunction()
#endif
        ;
}

inline QString newWorktree(const QString& parent, const QString& libraryName)
{
    if (parent.isEmpty() || !validFolderName(libraryName))
        return {};
    const QDir directory(parent);
    const QString base = directory.filePath(libraryName);
    if (!occupied(base))
        return base;
    for (int suffix = 1; suffix < 20; ++suffix) {
        const QString candidate = base + '-' + QString::number(suffix);
        if (!occupied(candidate))
            return candidate;
    }
    return {};
}

}

#endif
