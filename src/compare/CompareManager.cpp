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

#include "CompareManager.h"
#include "ScintillaNext.h"

#include <QHash>
#include <QScrollBar>
#include <QtGlobal>

namespace {

constexpr int COMPARE_MARGIN = 3;
constexpr int COMPARE_MARGIN_WIDTH = 18;

constexpr int MARK_COMPARE_ADDED = 16;
constexpr int MARK_COMPARE_DELETED = 17;
constexpr int MARK_COMPARE_MODIFIED = 18;

// Scintilla colors use 0xBBGGRR format
constexpr sptr_t COLOR_ADDED_BG = 0xB8F0B8;    // soft green
constexpr sptr_t COLOR_DELETED_BG = 0xC8C8FF;  // soft red
constexpr sptr_t COLOR_MODIFIED_BG = 0xB0ECFF; // soft yellow

QStringList extractLines(ScintillaNext *editor)
{
    const int count = static_cast<int>(editor->lineCount());
    QStringList lines;
    lines.reserve(count);
    for (int i = 0; i < count; ++i) {
        lines.append(QString::fromUtf8(editor->getLine(i)));
    }
    return lines;
}

void applyPlaceholderAnnotations(ScintillaNext *editor, const QHash<int, int> &placeholders)
{
    const int maxLine = static_cast<int>(editor->lineCount()) - 1;
    if (maxLine < 0) {
        return;
    }

    for (auto it = placeholders.cbegin(); it != placeholders.cend(); ++it) {
        const int line = qBound(0, it.key(), maxLine);
        const int count = it.value();
        if (count <= 0) {
            continue;
        }
        // Single space + (count - 1) newlines ensures Scintilla renders `count` blank placeholder lines
        QByteArray text(" ");
        if (count > 1) {
            text.append(QByteArray(count - 1, '\n'));
        }
        editor->annotationSetText(line, text.constData());
    }
}

} // namespace

CompareManager::CompareManager(QObject *parent)
    : QObject(parent)
{
}

CompareManager::~CompareManager()
{
    clearCompare();
}

bool CompareManager::isActive() const
{
    return leftEditor != nullptr && rightEditor != nullptr;
}

int CompareManager::differenceCount() const
{
    return diffHunks.size();
}

bool CompareManager::compare(ScintillaNext *left, ScintillaNext *right, const CompareOptions &options)
{
    if (!left || !right || left == right) {
        return false;
    }

    clearCompare();

    leftEditor = left;
    rightEditor = right;

    setupEditorVisuals(leftEditor);
    setupEditorVisuals(rightEditor);

    const DiffResult result = DiffEngine::computeDiff(
        extractLines(leftEditor),
        extractLines(rightEditor),
        options
    );

    applyDiffVisuals(result);
    connectSyncSignals();

    if (!diffHunks.isEmpty()) {
        jumpToHunk(0);
    }

    emit compareStateChanged(true, diffHunks.size());
    return true;
}

void CompareManager::clearCompare()
{
    for (const QMetaObject::Connection &conn : syncConnections) {
        disconnect(conn);
    }
    syncConnections.clear();

    if (leftEditor) {
        cleanupEditorVisuals(leftEditor);
    }
    if (rightEditor) {
        cleanupEditorVisuals(rightEditor);
    }

    const bool wasActive = isActive();
    leftEditor = nullptr;
    rightEditor = nullptr;
    diffHunks.clear();
    currentHunkIndex = -1;
    leftTopPlaceholders = 0;
    rightTopPlaceholders = 0;
    isSyncing = false;

    if (wasActive) {
        emit compareStateChanged(false, 0);
    }
}

void CompareManager::setupEditorVisuals(ScintillaNext *editor)
{
    editor->setMarginTypeN(COMPARE_MARGIN, static_cast<sptr_t>(Scintilla::MarginType::Text));
    editor->setMarginWidthN(COMPARE_MARGIN, COMPARE_MARGIN_WIDTH);
    editor->setMarginMaskN(COMPARE_MARGIN, 0);

    editor->markerDefine(MARK_COMPARE_ADDED, static_cast<sptr_t>(Scintilla::MarkerSymbol::Background));
    editor->markerSetBack(MARK_COMPARE_ADDED, COLOR_ADDED_BG);

    editor->markerDefine(MARK_COMPARE_DELETED, static_cast<sptr_t>(Scintilla::MarkerSymbol::Background));
    editor->markerSetBack(MARK_COMPARE_DELETED, COLOR_DELETED_BG);

    editor->markerDefine(MARK_COMPARE_MODIFIED, static_cast<sptr_t>(Scintilla::MarkerSymbol::Background));
    editor->markerSetBack(MARK_COMPARE_MODIFIED, COLOR_MODIFIED_BG);

    editor->annotationSetVisible(static_cast<sptr_t>(Scintilla::AnnotationVisible::Standard));
}

void CompareManager::cleanupEditorVisuals(ScintillaNext *editor)
{
    editor->markerDeleteAll(MARK_COMPARE_ADDED);
    editor->markerDeleteAll(MARK_COMPARE_DELETED);
    editor->markerDeleteAll(MARK_COMPARE_MODIFIED);
    editor->marginTextClearAll();
    editor->setMarginWidthN(COMPARE_MARGIN, 0);
    editor->annotationClearAll();
    editor->annotationSetVisible(static_cast<sptr_t>(Scintilla::AnnotationVisible::Hidden));
    editor->setViewportMargins(0, 0, 0, 0);
}

void CompareManager::applyDiffVisuals(const DiffResult &result)
{
    diffHunks.clear();
    leftTopPlaceholders = 0;
    rightTopPlaceholders = 0;
    QHash<int, int> leftPlaceholders;
    QHash<int, int> rightPlaceholders;

    for (const DiffHunk &h : result.hunks) {
        if (h.type == DiffType::Equal) {
            continue;
        }

        diffHunks.append(h);

        switch (h.type) {
        case DiffType::Added:
            for (int i = 0; i < h.rightCount; ++i) {
                const int line = h.rightStart + i;
                rightEditor->markerAdd(line, MARK_COMPARE_ADDED);
                rightEditor->marginSetText(line, "+");
            }
            if (h.rightCount > 0) {
                if (h.leftStart == 0) {
                    leftTopPlaceholders += h.rightCount;
                } else {
                    leftPlaceholders[h.leftStart - 1] += h.rightCount;
                }
            }
            break;

        case DiffType::Deleted:
            for (int i = 0; i < h.leftCount; ++i) {
                const int line = h.leftStart + i;
                leftEditor->markerAdd(line, MARK_COMPARE_DELETED);
                leftEditor->marginSetText(line, "-");
            }
            if (h.leftCount > 0) {
                if (h.rightStart == 0) {
                    rightTopPlaceholders += h.leftCount;
                } else {
                    rightPlaceholders[h.rightStart - 1] += h.leftCount;
                }
            }
            break;

        case DiffType::Modified:
            for (int i = 0; i < h.leftCount; ++i) {
                const int lLine = h.leftStart + i;
                const int rLine = h.rightStart + i;
                leftEditor->markerAdd(lLine, MARK_COMPARE_MODIFIED);
                leftEditor->marginSetText(lLine, "~");
                rightEditor->markerAdd(rLine, MARK_COMPARE_MODIFIED);
                rightEditor->marginSetText(rLine, "~");
            }
            break;

        case DiffType::Equal:
            break;
        }
    }

    applyPlaceholderAnnotations(leftEditor, leftPlaceholders);
    applyPlaceholderAnnotations(rightEditor, rightPlaceholders);
    updateTopMargins();
}

void CompareManager::updateTopMargins()
{
    if (!leftEditor || !rightEditor) {
        return;
    }

    const int leftLineHeight = qMax(1, static_cast<int>(leftEditor->textHeight(0)));
    const int rightLineHeight = qMax(1, static_cast<int>(rightEditor->textHeight(0)));

    const int leftScroll = leftEditor->verticalScrollBar()->value();
    const int rightScroll = rightEditor->verticalScrollBar()->value();

    // Virtual scroll position accounts for top placeholder lines before line 0
    const int leftVisibleTopLines = (leftScroll == 0) ? qMax(0, leftTopPlaceholders - rightScroll) : 0;
    const int rightVisibleTopLines = (rightScroll == 0) ? qMax(0, rightTopPlaceholders - leftScroll) : 0;

    leftEditor->setViewportMargins(0, leftVisibleTopLines * leftLineHeight, 0, 0);
    rightEditor->setViewportMargins(0, rightVisibleTopLines * rightLineHeight, 0, 0);
}

void CompareManager::connectSyncSignals()
{
    auto syncVertical = [this](ScintillaNext *source, ScintillaNext *target, int sourceTop, int targetTop) {
        if (isSyncing || !source || !target) {
            return;
        }
        isSyncing = true;
        const int virtualLine = source->verticalScrollBar()->value() + sourceTop;
        const int targetScroll = qMax(0, virtualLine - targetTop);
        target->verticalScrollBar()->setValue(targetScroll);
        updateTopMargins();
        isSyncing = false;
    };

    auto syncHorizontal = [this](ScintillaNext *source, ScintillaNext *target) {
        if (isSyncing || !source || !target) {
            return;
        }
        isSyncing = true;
        target->horizontalScrollBar()->setValue(source->horizontalScrollBar()->value());
        isSyncing = false;
    };

    syncConnections.append(connect(leftEditor->verticalScrollBar(), &QScrollBar::valueChanged, this, [=]() {
        syncVertical(leftEditor, rightEditor, leftTopPlaceholders, rightTopPlaceholders);
    }));
    syncConnections.append(connect(rightEditor->verticalScrollBar(), &QScrollBar::valueChanged, this, [=]() {
        syncVertical(rightEditor, leftEditor, rightTopPlaceholders, leftTopPlaceholders);
    }));

    syncConnections.append(connect(leftEditor->horizontalScrollBar(), &QScrollBar::valueChanged, this, [=]() {
        syncHorizontal(leftEditor, rightEditor);
    }));
    syncConnections.append(connect(rightEditor->horizontalScrollBar(), &QScrollBar::valueChanged, this, [=]() {
        syncHorizontal(rightEditor, leftEditor);
    }));

    // Auto-clear compare if either editor is closed or destroyed
    syncConnections.append(connect(leftEditor, &ScintillaNext::closed, this, &CompareManager::clearCompare));
    syncConnections.append(connect(rightEditor, &ScintillaNext::closed, this, &CompareManager::clearCompare));
    syncConnections.append(connect(leftEditor, &QObject::destroyed, this, [this]() {
        leftEditor = nullptr;
        clearCompare();
    }));
    syncConnections.append(connect(rightEditor, &QObject::destroyed, this, [this]() {
        rightEditor = nullptr;
        clearCompare();
    }));
}

void CompareManager::nextDifference(ScintillaNext *focusedEditor)
{
    if (!isActive() || diffHunks.isEmpty()) {
        return;
    }

    if (focusedEditor == leftEditor || focusedEditor == rightEditor) {
        const bool isLeft = (focusedEditor == leftEditor);
        const int curLine = static_cast<int>(focusedEditor->lineFromPosition(focusedEditor->currentPos()));
        for (int i = 0; i < diffHunks.size(); ++i) {
            const int hunkLine = isLeft ? diffHunks[i].leftStart : diffHunks[i].rightStart;
            if (hunkLine > curLine) {
                jumpToHunk(i);
                return;
            }
        }
        jumpToHunk(0);
        return;
    }

    const int nextIdx = (currentHunkIndex + 1) % diffHunks.size();
    jumpToHunk(nextIdx);
}

void CompareManager::previousDifference(ScintillaNext *focusedEditor)
{
    if (!isActive() || diffHunks.isEmpty()) {
        return;
    }

    if (focusedEditor == leftEditor || focusedEditor == rightEditor) {
        const bool isLeft = (focusedEditor == leftEditor);
        const int curLine = static_cast<int>(focusedEditor->lineFromPosition(focusedEditor->currentPos()));
        for (int i = diffHunks.size() - 1; i >= 0; --i) {
            const int hunkLine = isLeft ? diffHunks[i].leftStart : diffHunks[i].rightStart;
            if (hunkLine < curLine) {
                jumpToHunk(i);
                return;
            }
        }
        jumpToHunk(diffHunks.size() - 1);
        return;
    }

    const int prevIdx = (currentHunkIndex - 1 + diffHunks.size()) % diffHunks.size();
    jumpToHunk(prevIdx);
}

void CompareManager::jumpToHunk(int index)
{
    if (!isActive() || index < 0 || index >= diffHunks.size()) {
        return;
    }

    currentHunkIndex = index;
    const DiffHunk &h = diffHunks[index];

    const int leftLine = qBound(0, h.leftStart, qMax(0, static_cast<int>(leftEditor->lineCount()) - 1));
    const int rightLine = qBound(0, h.rightStart, qMax(0, static_cast<int>(rightEditor->lineCount()) - 1));

    isSyncing = true;
    leftEditor->gotoLine(leftLine);
    rightEditor->gotoLine(rightLine);
    leftEditor->setFirstVisibleLine(qMax(0, leftLine - 3));
    rightEditor->setFirstVisibleLine(qMax(0, rightLine - 3));
    updateTopMargins();
    isSyncing = false;
}

