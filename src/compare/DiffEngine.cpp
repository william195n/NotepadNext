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

#include "DiffEngine.h"

#include <QtGlobal>
#include <algorithm>
#include <vector>

namespace {

enum class EditOp
{
    Equal,
    Delete,
    Insert
};

struct RawEdit
{
    EditOp op;
    int leftIdx;
    int rightIdx;
};

QStringList normalizeLines(const QStringList &lines, const CompareOptions &options)
{
    QStringList out;
    out.reserve(lines.size());
    for (const QString &line : lines) {
        out.append(DiffEngine::normalizeLine(line, options));
    }
    return out;
}

std::vector<RawEdit> myersDiff(const QStringList &a, const QStringList &b)
{
    const int n = a.size();
    const int m = b.size();
    const int maxEdit = n + m;
    const int maxD = qMin(maxEdit, 4000);
    const int offset = maxD;

    std::vector<int> v(2 * maxD + 1, 0);
    std::vector<std::vector<int>> trace;
    trace.reserve(qMin(maxD + 1, 512));

    bool found = false;
    int finalD = 0;

    for (int d = 0; d <= maxD; ++d) {
        trace.push_back(v);

        for (int k = -d; k <= d; k += 2) {
            int x = 0;
            if (k == -d || (k != d && v[offset + k - 1] < v[offset + k + 1])) {
                x = v[offset + k + 1];
            } else {
                x = v[offset + k - 1] + 1;
            }
            int y = x - k;

            while (x < n && y < m && a[x] == b[y]) {
                ++x;
                ++y;
            }

            v[offset + k] = x;

            if (x >= n && y >= m) {
                found = true;
                finalD = d;
                break;
            }
        }

        if (found) {
            break;
        }
    }

    if (!found) {
        // Fallback when edit distance exceeds maxD: match common prefix/suffix and mark middle as delete+insert
        int prefix = 0;
        while (prefix < n && prefix < m && a[prefix] == b[prefix]) {
            ++prefix;
        }
        int suffix = 0;
        while (suffix < (n - prefix) && suffix < (m - prefix) && a[n - 1 - suffix] == b[m - 1 - suffix]) {
            ++suffix;
        }

        std::vector<RawEdit> fallback;
        fallback.reserve(n + m);
        for (int i = 0; i < prefix; ++i) {
            fallback.push_back({EditOp::Equal, i, i});
        }
        for (int i = prefix; i < n - suffix; ++i) {
            fallback.push_back({EditOp::Delete, i, prefix});
        }
        for (int j = prefix; j < m - suffix; ++j) {
            fallback.push_back({EditOp::Insert, n - suffix, j});
        }
        for (int s = 0; s < suffix; ++s) {
            fallback.push_back({EditOp::Equal, n - suffix + s, m - suffix + s});
        }
        return fallback;
    }

    std::vector<RawEdit> reversed;
    reversed.reserve(maxEdit);

    int x = n;
    int y = m;

    for (int d = finalD; d > 0; --d) {
        const std::vector<int> &prevV = trace[d];
        const int k = x - y;

        int prevK = 0;
        if (k == -d || (k != d && prevV[offset + k - 1] < prevV[offset + k + 1])) {
            prevK = k + 1;
        } else {
            prevK = k - 1;
        }

        const int prevX = prevV[offset + prevK];
        const int prevY = prevX - prevK;

        while (x > prevX && y > prevY) {
            --x;
            --y;
            reversed.push_back({EditOp::Equal, x, y});
        }

        if (x > prevX) {
            --x;
            reversed.push_back({EditOp::Delete, x, y});
        } else if (y > prevY) {
            --y;
            reversed.push_back({EditOp::Insert, x, y});
        }
    }

    while (x > 0 && y > 0) {
        --x;
        --y;
        reversed.push_back({EditOp::Equal, x, y});
    }

    std::reverse(reversed.begin(), reversed.end());
    return reversed;
}

} // namespace

QString DiffEngine::normalizeLine(const QString &line, const CompareOptions &options)
{
    QString result = line;

    // Always strip trailing CR/LF so CRLF vs LF differences alone do not pollute line diffs
    while (result.endsWith(QLatin1Char('\n')) || result.endsWith(QLatin1Char('\r'))) {
        result.chop(1);
    }

    if (options.ignoreWhitespace) {
        QString stripped;
        stripped.reserve(result.size());
        for (const QChar ch : result) {
            if (ch != QLatin1Char(' ') && ch != QLatin1Char('\t')) {
                stripped.append(ch);
            }
        }
        result = std::move(stripped);
    }

    if (options.ignoreCase) {
        result = result.toLower();
    }

    return result;
}

DiffResult DiffEngine::computeDiff(const QStringList &leftLines,
                                   const QStringList &rightLines,
                                   const CompareOptions &options)
{
    DiffResult result;

    const QStringList normLeft = normalizeLines(leftLines, options);
    const QStringList normRight = normalizeLines(rightLines, options);
    const std::vector<RawEdit> edits = myersDiff(normLeft, normRight);

    const int totalEdits = static_cast<int>(edits.size());
    int i = 0;

    while (i < totalEdits) {
        if (edits[i].op == EditOp::Equal) {
            const int startLeft = edits[i].leftIdx;
            const int startRight = edits[i].rightIdx;
            int count = 0;
            while (i < totalEdits && edits[i].op == EditOp::Equal) {
                ++count;
                ++i;
            }
            result.hunks.append({DiffType::Equal, startLeft, count, startRight, count});
            continue;
        }

        // Collect contiguous non-equal block (deletes and inserts) and pair into Modified + remainder
        const int leftStart = edits[i].leftIdx;
        const int rightStart = edits[i].rightIdx;
        int delCount = 0;
        int insCount = 0;

        while (i < totalEdits && edits[i].op != EditOp::Equal) {
            if (edits[i].op == EditOp::Delete) {
                ++delCount;
            } else {
                ++insCount;
            }
            ++i;
        }

        const int modifiedCount = qMin(delCount, insCount);
        if (modifiedCount > 0) {
            result.hunks.append({DiffType::Modified, leftStart, modifiedCount, rightStart, modifiedCount});
        }

        if (delCount > modifiedCount) {
            result.hunks.append({
                DiffType::Deleted,
                leftStart + modifiedCount,
                delCount - modifiedCount,
                rightStart + modifiedCount,
                0
            });
        }

        if (insCount > modifiedCount) {
            result.hunks.append({
                DiffType::Added,
                leftStart + modifiedCount,
                0,
                rightStart + modifiedCount,
                insCount - modifiedCount
            });
        }
    }

    return result;
}
