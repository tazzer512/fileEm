# fileEm behaviour specification (BDD)

Gherkin feature files that describe everything fileEm does: its acceptance tests. Never edit them to make the app
pass.

The scenarios describe behaviour, not widgets: no Qt names. The step definitions talk to the app through a test
driver (`cpp/tests/bdd/driver`).

## Layout

```
spec/features/
  core/        toolkit-free logic: names, formats, sorting, session, bookmarks, search, preview text
  images/      image readers: Photoshop, camera raw, JPEG 2000, Netpbm, common formats
  operations/  copy, move, delete, trash, conflicts, archives, pause/cancel, integrity
  platform/    shell launching, volumes and eject commands, folder watching, clipboard, packaging
  ui/          the main window and its other windows, end to end
```

## Tags

| Tag | Meaning |
| --- | --- |
| `@new` | Behaviour added after the first set of scenarios was written. |
| `@M<n>` | The milestone the scenario belongs to (the BDD runner runs those up to `FILEEM_BDD_MILESTONE`, see `CPP.md` → "BDD"). Feature and scenario tags add up; the highest one counts. |
| `@linux`, `@windows` | Runs only on that platform. fileEm has no Windows build: `@windows` scenarios are always skipped. |
| `@ui` | Needs the main window (headless: `QT_QPA_PLATFORM=offscreen`). Everything else runs without a window. |
| `@manual` | Cannot be automated headless (native drag & drop with other apps, a real USB eject, a real Trash). Listed in the release checklist; the runner skips it. |
| `@slow` | Takes seconds by nature (debounce, timeouts). Still part of every full run. |

macOS was added after the scenarios were written: they state the Linux behaviour; what differs on macOS is in
`CPP.md` → "macOS".

## World and step conventions

Every scenario runs in a fresh **world**:

- `<tmp>` is a new empty temp folder. Relative paths in steps are relative to `<tmp>`; `/` separates
  path parts on every platform.
- The app (when `@ui`) is started with its session file in a temp config folder next to `<tmp>` (`<tmp>-config`), the
  config folder never touches the user's real one, and **no real program is launched**:
  `FILEEM_NO_LAUNCH=1` makes open / terminal / reveal only record `"open <path>"`, `"terminal <path>"`,
  `"reveal <path>"` (`Then the app asked to open "…"`).
- Trash is never used for real: tests trash paths that don't exist, or use the fake trash the driver
  installs (`Given a test trash`). Eject goes to a fake ejector, drives are faked
  (`Given a removable drive "…"`). Time for speed/ETA is a fake clock.
- Links: `Given a link …` creates a symbolic link. Where the OS refuses the scenario is skipped
  with that reason, not failed (this was for Windows, which fileEm no longer builds for).
- Waiting: every `Then` about the UI or the disk waits up to 10 s for the condition (never a fixed
  sleep). `Then … stays …` checks a condition is still true after the app went idle.

Common steps (reuse these phrasings; add new ones only for new kinds of facts):

```gherkin
Given a folder "<path>"
Given a file "<path>" containing "<text>"
Given a file "<path>" of <n> bytes
Given the files:                 | path | content |      (a folder when path ends with "/")
Given a link "<path>" to "<target>"
Given fileEm is showing "<path>"                         (left side, one tab, Details view)
When I press "<keys>"            e.g. "F2", "Ctrl+Shift+N", "Alt+Left", "Shift+Delete"
When I type "<text>"
When I select "<a>, <b>"                                (in the active tab, exact names)
When I choose "<item> > <sub item>" in the menu of "<name>" | of empty space | of the tree folder "<path>"
When I answer the dialog with "<text>"                  (replaces the field's selection, then OK)
When I click "<button>" in the dialog
Then the list shows "<a>, <b>, <c>"                    (exact names in display order)
Then "<a>, <b>" is selected                             (exactly these, in display order)
Then the tab shows "<path>"
Then the file "<path>" exists | does not exist | contains "<text>"
Then a dialog says "<text>"                             (substring of any open dialog's text)
Then the session has "<key>" = "<value>"
```

Names in lists never contain ", ". Sizes are written the way `Formats` prints them.

## Running

fileEm runs them with its BDD runner (`ctest -L bdd`, see `CPP.md`); `gherkin_test` checks that
every feature parses.
