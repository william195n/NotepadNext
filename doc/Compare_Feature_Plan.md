# Notepad Next 内置文件比较（Compare）功能实现计划

## 1. 需求确认
- **内置实现**：不依赖外部插件，直接基于 Scintilla 与 `Qt-Advanced-Docking-System`（`DockedEditor`）实现。
- **对比目标选择**：
  - 若当前已有左右（或多个）分屏（`openedDockAreas().size() >= 2`）：直接对比前两个分屏中当前激活的标签页。
  - 若当前为单分屏且打开了多个标签页（`>= 2`）：自动对比**当前标签页**与**相邻标签页**（优先取下一个标签页；若当前已是最后一个，则取前一个标签页），并自动将后者移动到右侧新建分屏（`ads::RightDockWidgetArea`）。
  - 若当前不足 2 个打开的标签页：在状态栏或提示中告知用户需要至少两个文件。
- **默认对比规则**：默认开启 **忽略空格/Tab** 与 **忽略大小写**（同时在菜单中提供可勾选项，默认选中）。
- **快捷键**：
  - `Ctrl+Alt+C`：Compare（开始对比）
  - `Ctrl+Alt+X`：Clear Active Compare（取消当前对比）
  - `Alt+PgUp`：Previous Difference（跳到上一个不同）
  - `Alt+PgDown`：Next Difference（跳到下一个不同）

---

## 2. 进度跟踪（Progress Tracker）

> 每完成一个步骤，将对应条目更新为 `[x]`，便于中断后接续。

- [x] **Step 1**：实现行级 Diff 算法模块 `DiffEngine`（`src/compare/DiffEngine.h`、`src/compare/DiffEngine.cpp`）
- [x] **Step 2**：在 `DockedEditor` 中增加分屏辅助方法（获取对比双编辑器 / 自动向右分屏）
- [x] **Step 3**：实现 `CompareManager`（`src/compare/CompareManager.h`、`src/compare/CompareManager.cpp`），包含 Scintilla Marker/Margin 渲染、Annotation 占位对齐、双向同步滚动、上/下一处差异跳转与清理
- [x] **Step 4**：在 `MainWindow`（`.ui` / `.h` / `.cpp`）中添加菜单项、快捷键与默认勾选选项，并接入 `CompareManager`
- [x] **Step 5**：将新文件注册到 `src/CMakeLists.txt`，并更新 `info.txt` 与 `README.md` 后提交推送

---

## 3. 详细技术设计

### 3.1 Diff 算法模块（`src/compare/DiffEngine.h/.cpp`）
- **行归一化（Normalization）**：
  - 对每一行文本进行预处理用于比对（不修改编辑器原始内容）：
    - 若 `ignoreWhitespace == true`：移除所有空格 `' '`、制表符 `'\t'` 以及行尾 `'\r'` / `'\n'`。
    - 若 `ignoreCase == true`：统一转为小写 `toLower()`。
- **Myers Diff（或优化 LCS）**：
  - 输入：`QStringList leftLines`、`QStringList rightLines`、`CompareOptions`。
  - 使用 Myers `O((N+M)D)` 算法计算最短编辑脚本（SES），生成按顺序排列的 `DiffOp`（`Equal`、`Insert`、`Delete`）。
  - **大文件保护**：若两文件行数乘积过大或差异过多，设置合理的退化/上限保护避免卡顿。
- **差异块归并（Hunk Merging）**：
  - 将连续的 `Delete` 后紧跟的 `Insert` 配对归并为 `Modify`（对应位置逐行配对为修改，多出来的部分仍为 `Delete` 或 `Insert`）。
  - 记录每个差异块（Hunk）在左/右两侧的起始行号，供 `Alt+PgUp` / `Alt+PgDown` 跳转使用。

### 3.2 Scintilla 资源分配（避免与现有功能冲突）
- 现有占用情况（参考 `EditorManager.cpp`、`BookMarkDecorator.cpp`、`ScintillaNext.cpp`）：
  - Margin 0：行号（`LineNumbers`）
  - Margin 1：书签与隐藏行（`MARK_BOOKMARK`、`MARK_HIDELINES*`）
  - Margin 2：代码折叠（`SC_MASK_FOLDERS`）
  - Marker 25~31：折叠标记
- **Compare 专用分配**：
  - **Margin 3**：`MarginType::Text`（宽度约 `18` px），用 `marginSetText` 显示 `+`（新增）、`-`（删除）、`~`（修改）。
  - **Marker 16**：`MarkerSymbol::Background`，浅绿色背景（新增行）。
  - **Marker 17**：`MarkerSymbol::Background`，浅红色背景（删除行）。
  - **Marker 18**：`MarkerSymbol::Background`，浅黄色背景（修改行）。
  - Margin 3 的 `setMarginMaskN` 设为 `0`（纯文本 Margin 不绘制 Marker 图标，背景色由 Scintilla 自动铺满整行）。

### 3.3 左右对齐（Annotation 占位空行）
- 使用 Scintilla Annotation：
  - `editor->annotationSetVisible(static_cast<sptr_t>(Scintilla::AnnotationVisible::Standard))`
  - 当一侧连续出现 `k` 行纯 `Insert` 或纯 `Delete` 时，在另一侧对应位置的前一行下方插入 `k - 1` 个 `\n`（即 `k` 行空白 Annotation），使两侧下一段 `Equal` 行在视觉高度上完全对齐。
  - **第 0 行前缺行的边界情况**：由于 Scintilla 的 Annotation 只能附着在已有行下方，若差异位于文件开头（第 0 行之前），可在第 0 行挂接或记录顶部偏移并在滚动同步时补偿。

### 3.4 同步滚动与生命周期（`src/compare/CompareManager.h/.cpp`）
- **双向同步滚动**：
  - 连接左右两侧 `verticalScrollBar()->valueChanged` 和 `horizontalScrollBar()->valueChanged`。
  - 使用 `bool isSyncing` 防重入锁，避免 A 同步 B 再触发 B 同步 A 的死循环。
- **差异导航**：
  - 维护有序的差异起始行列表（分别记录左/右行号）。
  - `nextDifference()`（`Alt+PgDown`）：根据当前焦点编辑器光标所在行，跳到下一处差异并居中/滚动可见。
  - `previousDifference()`（`Alt+PgUp`）：跳到上一处差异。
- **清理（`Ctrl+Alt+X` / 关闭文件）**：
  - `clearCompare()`：清除两侧 Marker 16/17/18、`marginTextClearAll()`、将 Margin 3 宽度设为 `0`、`annotationClearAll()`、断开滚动同步信号连接并清空状态。
  - 监听两侧 `ScintillaNext::closed`（或 `QObject::destroyed`），任一标签页关闭时自动调用 `clearCompare()`。

### 3.5 分屏与菜单集成
- **DockedEditor**（`src/DockedEditor.h/.cpp`）：
  - 新增 `ensureSplitForCompare(ScintillaNext *&left, ScintillaNext *&right)`：
    - 若 `dockManager->openedDockAreas().size() >= 2`，取前两个分屏的当前激活编辑器。
    - 若只有 1 个分屏且 `tabBar->count() >= 2`，取当前编辑器与相邻编辑器，将右侧编辑器对应的 `CDockWidget` 移动到 `ads::RightDockWidgetArea` 实现左右分屏。
- **MainWindow**（`src/dialogs/MainWindow.ui/.h/.cpp`）：
  - 在菜单栏新增 `Compare` 菜单（或置于 `View` 下，建议独立 `Compare` 菜单更直观）：
    - `Compare`（`Ctrl+Alt+C`）
    - `Clear Active Compare`（`Ctrl+Alt+X`）
    - 分隔线
    - `Previous Difference`（`Alt+PgUp`）
    - `Next Difference`（`Alt+PgDown`）
    - 分隔线
    - `Ignore Whitespace (Spaces && Tabs)`（默认勾选）
    - `Ignore Case`（默认勾选）

