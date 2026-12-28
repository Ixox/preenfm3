# Markdown file + line link tests

Target: `firmware/src/app/synth/Timbre.cpp`, line 111.

Line 111 is the closing brace of `__canTranspose()`.

## Clickable attempts

| # | Rendered link | Markdown source | Notes |
|---|---|---|---|
| 1 | [Timbre.cpp:111](../firmware/src/app/synth/Timbre.cpp#L111) | `[Timbre.cpp:111](../firmware/src/app/synth/Timbre.cpp#L111)` | Relative to this `doc/` file; GitHub/GitLab/VS Code preview style. |
| 2 | [Timbre.cpp:111](firmware/src/app/synth/Timbre.cpp#L111) | `[Timbre.cpp:111](firmware/src/app/synth/Timbre.cpp#L111)` | Repo-root relative; may resolve to `doc/firmware/...` and fail. |
| 3 | [Timbre.cpp:111](/home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp#L111) | `[Timbre.cpp:111](/home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp#L111)` | Absolute filesystem path. |
| 4 | [Timbre.cpp:111](file:///home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp#L111) | `[Timbre.cpp:111](file:///home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp#L111)` | `file://` URL with `#L111`. |
| 5 | [Timbre.cpp:111](file:///home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp:111) | `[Timbre.cpp:111](file:///home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp:111)` | `file://` URL with `:111`. |
| 6 | [Timbre.cpp:111](vscode://file/home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp:111) | `[Timbre.cpp:111](vscode://file/home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp:111)` | VS Code URI, single slash after `file`. |
| 7 | [Timbre.cpp:111](vscode://file//home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp:111) | `[Timbre.cpp:111](vscode://file//home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp:111)` | VS Code URI, double slash variant. |
| 8 | [Timbre.cpp:111](../firmware/src/app/synth/Timbre.cpp:111) | `[Timbre.cpp:111](../firmware/src/app/synth/Timbre.cpp:111)` | Relative path with `:111`; not standard Markdown. |
| 9 | [Timbre.cpp:111](../firmware/src/app/synth/Timbre.cpp) | `[Timbre.cpp:111](../firmware/src/app/synth/Timbre.cpp)` | Relative path, no line. |
| 10 | [Timbre.cpp:111](<../firmware/src/app/synth/Timbre.cpp#L111>) | `[Timbre.cpp:111](<../firmware/src/app/synth/Timbre.cpp#L111>)` | Angle-bracket form. |
| 11 | [Timbre.cpp:111](../firmware/src/app/synth/Timbre.cpp#L111-L111) | `[Timbre.cpp:111](../firmware/src/app/synth/Timbre.cpp#L111-L111)` | Line-range fragment. |
| 12 | [Timbre.cpp:111](../firmware/src/app/synth/Timbre.cpp#L111 "Timbre.cpp line 111") | `[Timbre.cpp:111](../firmware/src/app/synth/Timbre.cpp#L111 "Timbre.cpp line 111")` | Link with title. |

Reference-style link:

```markdown
[Timbre.cpp:111][timbre]
[timbre]: ../firmware/src/app/synth/Timbre.cpp#L111
```

Rendered: [Timbre.cpp:111][timbre]

[timbre]: ../firmware/src/app/synth/Timbre.cpp#L111

## Line-range attempts

| # | Rendered link | Markdown source | Notes |
|---|---|---|---|
| 13 | [Timbre.cpp:111-125](../firmware/src/app/synth/Timbre.cpp#L111-L125) | `[Timbre.cpp:111-125](../firmware/src/app/synth/Timbre.cpp#L111-L125)` | GitHub/GitLab range anchor. |
| 14 | [Timbre.cpp:111-125](../firmware/src/app/synth/Timbre.cpp#L111-125) | `[Timbre.cpp:111-125](../firmware/src/app/synth/Timbre.cpp#L111-125)` | Second line without `L`; likely invalid. |
| 15 | [Timbre.cpp:111-125](../firmware/src/app/synth/Timbre.cpp#L111C1-L125C1) | `[Timbre.cpp:111-125](../firmware/src/app/synth/Timbre.cpp#L111C1-L125C1)` | Column anchors (GitHub). |
| 16 | [Timbre.cpp:111-125](vscode://file/home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp:111:1) | `[Timbre.cpp:111-125](vscode://file/home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp:111:1)` | VS Code opens line 111, column 1; no end line. |
| 17 | [Timbre.cpp:111-125](file:///home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp#L111-L125) | `[Timbre.cpp:111-125](file:///home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp#L111-L125)` | `file://` range; viewer-dependent. |
| 18 | [Timbre.cpp:111-125](../firmware/src/app/synth/Timbre.cpp#L111-L125 "lines 111-125") | `[Timbre.cpp:111-125](../firmware/src/app/synth/Timbre.cpp#L111-L125 "lines 111-125")` | Range with title. |

Notes:

- GitHub/GitLab: `#L111-L125` selects/highlights the range. `#L111-125` likely does not.
- VS Code built-in preview: the `#L111-L125` fragment may open the file at
  line 111 but range selection is not guaranteed. The
  `vscode://file/...:line:column` URI has no end-line parameter; it opens at
  line 111, column 1.
- If attempt 13 works in your viewer, use `#L111-L125` for ranges. If not,
  only single-line anchors are supported.

## Method-name attempts (VS Code)

These use VS Code command URIs. They are VS Code-specific and are not executed
by GitHub/GitLab or a plain browser.

| # | Rendered link | Markdown source | Notes |
|---|---|---|---|
| 19 | [Search Timbre::midiData](command:workbench.action.quickOpen?%22%23Timbre%3A%3AmidiData%22) | `[Search Timbre::midiData](command:workbench.action.quickOpen?%22%23Timbre%3A%3AmidiData%22)` | Quick Open workspace symbol search. |
| 20 | [Search midiData](command:workbench.action.quickOpen?%22%23midiData%22) | `[Search midiData](command:workbench.action.quickOpen?%22%23midiData%22)` | Broader symbol search. |
| 21 | [Search Timbre](command:workbench.action.quickOpen?%22%23Timbre%22) | `[Search Timbre](command:workbench.action.quickOpen?%22%23Timbre%22)` | Search by class name. |
| 22 | [Search current file](command:workbench.action.quickOpen?%22%40midiData%22) | `[Search current file](command:workbench.action.quickOpen?%22%40midiData%22)` | `@` searches the active file, which is `test.md` here. |
| 23 | [Open method line](vscode://file/home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp:947) | `[Open method line](vscode://file/home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp:947)` | Direct line; breaks when code moves. |
| 24 | [Go to symbol in file](command:workbench.action.gotoSymbol?%22midiData%22) | `[Go to symbol in file](command:workbench.action.gotoSymbol?%22midiData%22)` | Acts on the active editor, likely `test.md`. |
| 25 | [Find in files](command:workbench.action.findInFiles?%22Timbre%3A%3AmidiData%22) | `[Find in files](command:workbench.action.findInFiles?%22Timbre%3A%3AmidiData%22)` | Argument shape may differ. |
| 26 | [Command URI array form](command:workbench.action.quickOpen?%5B%22%23Timbre%3A%3AmidiData%22%5D) | `[Command URI array form](command:workbench.action.quickOpen?%5B%22%23Timbre%3A%3AmidiData%22%5D)` | JSON array argument form. |
| 27 | [Command URI no quotes](command:workbench.action.quickOpen?%23Timbre%3A%3AmidiData) | `[Command URI no quotes](command:workbench.action.quickOpen?%23Timbre%3A%3AmidiData)` | Likely invalid. |
| 28 | [Command URI with title](command:workbench.action.quickOpen?%22%23Timbre%3A%3AmidiData%22 "search Timbre::midiData") | `[Command URI with title](command:workbench.action.quickOpen?%22%23Timbre%3A%3AmidiData%22 "search Timbre::midiData")` | Title variant. |

Notes:

- `%22` is `"`, `%23` is `#`, `%3A` is `:`, `%40` is `@`, `%5B`/`%5D` are
  `[`/`]`.
- In Quick Open, `#` means "Go to Symbol in Workspace"; `@` means "Go to
  Symbol in File".
- The C++ symbol provider (clangd or C++ IntelliSense) must be active.
- The command URI opens the search; press Enter to jump. It does not jump
  automatically.
- The Markdown preview security setting may block command URIs. If so, only
  line links work.
- If attempt 19 works, use `command:workbench.action.quickOpen?%22%23Class%3A%3Amethod%22`
  for method links. If not, use the line anchor and accept that it moves when
  the code changes.

## Which format is correct?

It depends on the Markdown viewer:

- **GitHub / GitLab / VS Code Markdown preview (in-repo docs):**
  use a path relative to the Markdown file:

  ```markdown
  [Timbre.cpp:111](../firmware/src/app/synth/Timbre.cpp#L111)
  ```

  The `#L111` fragment is the GitHub-style line anchor.

- **VS Code direct open:**
  use the `vscode://` URI:

  ```markdown
  [Timbre.cpp:111](vscode://file/home/xavier/git/preenfm3/firmware/src/app/synth/Timbre.cpp:111)
  ```

  Some VS Code versions expect `vscode://file//home/...` instead.

- **Browser / local HTTP server:**
  relative links work when the server serves the repository root. Absolute
  `/home/...` becomes a URL path and normally fails. `file:///home/...` may
  work in the browser but is often blocked for local files.

- **Plain `path:line` text** is not a link. It is only a convention used in
  terminal output and code reviews.

## Result

Note which attempt worked for you:

| Attempt | Works? |
|---|---|
| 1 | |
| 2 | |
| 3 | |
| 4 | |
| 5 | |
| 6 | |
| 7 | |
| 8 | |
| 9 | |
| 10 | |
| 11 | |
| 12 | |
| 13 | |
| 14 | |
| 15 | |
| 16 | |
| 17 | |
| 18 | |
| 19 | |
| 20 | |
| 21 | |
| 22 | |
| 23 | |
| 24 | |
| 25 | |
| 26 | |
| 27 | |
| 28 | |
