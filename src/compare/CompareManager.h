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

#ifndef COMPAREMANAGER_H
#define COMPAREMANAGER_H

#include <QObject>
#include <QMetaObject>
#include <QVector>

#include "DiffEngine.h"

class ScintillaNext;

class CompareManager : public QObject
{
    Q_OBJECT

public:
    explicit CompareManager(QObject *parent = nullptr);
    ~CompareManager() override;

    bool isActive() const;
    int differenceCount() const;

    bool compare(ScintillaNext *left, ScintillaNext *right, const CompareOptions &options);
    void clearCompare();

    void nextDifference(ScintillaNext *focusedEditor = nullptr);
    void previousDifference(ScintillaNext *focusedEditor = nullptr);

signals:
    void compareStateChanged(bool active, int diffCount);

private:
    void setupEditorVisuals(ScintillaNext *editor);
    void cleanupEditorVisuals(ScintillaNext *editor);
    void applyDiffVisuals(const DiffResult &result);
    void updateTopMargins();
    void connectSyncSignals();
    void jumpToHunk(int index);

    ScintillaNext *leftEditor = nullptr;
    ScintillaNext *rightEditor = nullptr;
    QVector<DiffHunk> diffHunks;
    int currentHunkIndex = -1;
    int leftTopPlaceholders = 0;
    int rightTopPlaceholders = 0;
    bool isSyncing = false;
    QVector<QMetaObject::Connection> syncConnections;
};

#endif // COMPAREMANAGER_H

