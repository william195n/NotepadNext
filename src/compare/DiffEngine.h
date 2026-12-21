/*
 * This file is part of Notepad Next.
 *
 * Notepad Next is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Notepad Next is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Notepad Next.  If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef DIFFENGINE_H
#define DIFFENGINE_H

#include <QString>
#include <QStringList>
#include <QVector>

struct CompareOptions
{
    bool ignoreWhitespace = true;
    bool ignoreCase = true;
};

enum class DiffType
{
    Equal,
    Added,
    Deleted,
    Modified
};

struct DiffHunk
{
    DiffType type = DiffType::Equal;
    int leftStart = 0;
    int leftCount = 0;
    int rightStart = 0;
    int rightCount = 0;
};

struct DiffResult
{
    QVector<DiffHunk> hunks;

    bool hasDifferences() const
    {
        for (const DiffHunk &h : hunks) {
            if (h.type != DiffType::Equal) {
                return true;
            }
        }
        return false;
    }
};

class DiffEngine
{
public:
    static QString normalizeLine(const QString &line, const CompareOptions &options);
    static DiffResult computeDiff(const QStringList &leftLines,
                                  const QStringList &rightLines,
                                  const CompareOptions &options = CompareOptions());
};

#endif // DIFFENGINE_H

