@ui @M7
Feature: Clipboard, operations and the progress window
  Ctrl+C / Ctrl+X / Ctrl+V go through the OS clipboard. Every operation runs on its own thread;
  one progress window per main window stacks a row per operation still running after 350 ms,
  each with Pause/Resume and Cancel. Conflicts are asked inside the row, never in a modal dialog.

  @java:MainWindowUiTest.copyAndPasteThroughTheClipboard
  Scenario: Copy and paste
    Given a file "from/c.txt" containing "c"
    And a folder "to"
    And fileEm is showing "from"
    When I select "c.txt"
    And I press "Ctrl+C"
    And I open "to"
    And I press "Ctrl+V"
    Then the file "to/c.txt" exists
    And the file "from/c.txt" exists

  @java:MainWindowUiTest.cutAndPasteMoves
  Scenario: Cut and paste moves, once
    Given a file "from/m.txt" containing "m"
    And a folder "to"
    And fileEm is showing "from"
    When I select "m.txt"
    And I press "Ctrl+X"
    And I open "to"
    And I press "Ctrl+V"
    Then the file "to/m.txt" exists
    And the file "from/m.txt" does not exist
    And the clipboard is empty

  @java:MainWindowUiTest.conflictDialogKeepBoth
  Scenario: A conflict answered "Keep both" in the progress row
    Given a file "from/a.txt" containing "new"
    And a file "to/a.txt" containing "existing"
    And fileEm shows "from" on the left and "to" on the right
    When I select "a.txt"
    And I press "F5"
    And I click "OK" in the dialog
    And I answer the conflict in the progress row with "Keep both"
    Then the file "to/a (2).txt" contains "new"
    And the file "to/a.txt" contains "existing"

  @java:MainWindowUiTest.conflictQuestionsOfConcurrentOperationsAreAnsweredIndependentlyWithoutBlockingTheApp
  Scenario: Two operations ask at once; each is answered on its own and the app stays usable
    Given two copies that both conflict with an existing file
    When both are started
    Then the progress window shows both questions
    And no modal dialog is open
    When I press "Ctrl+T" in the main window
    Then the left side has 2 tabs
    When I answer the first question with "Skip"
    Then the first operation finishes while the second still asks
    When I answer the second question with "Replace"
    Then the second operation finishes and its target holds the new content
    And the progress window closes

  @java:MainWindowUiTest.cancellingAnOperationThatAsksAboutAConflictKeepsTheExistingFile
  Scenario: Cancelling an operation that asks keeps the existing file
    Given a copy that asks about "a.txt" which exists with "existing"
    Then its Pause button is disabled while it asks
    When I click its Cancel button
    Then the operation is cancelled
    And the progress window closes
    And the target "a.txt" contains "existing"

  @java:MainWindowUiTest.concurrentOperationsStackInOneProgressWindowAndCancelIndependently
  Scenario: Operations stack in one window and cancel independently
    Given two long-running copies "first.txt" and "second.txt"
    Then one progress window lists both, titled "2 operations in progress", with the app icon
    When I cancel the first
    Then the second keeps running
    And the window is titled "Copying \"second.txt\"…"

  @java:MainWindowUiTest.pauseButtonPausesAndResumesAnOperation
  Scenario: Pause and resume
    Given a long-running copy with a step left
    Then its row's button says "Pause"
    When I click "Pause"
    Then the operation is paused and the button says "Resume"
    And it waits at the next step without finishing
    When I click "Resume"
    Then it finishes
    And the progress window closes

  @java:MainWindowUiTest.cancellingAPausedOperationStopsIt
  Scenario: Cancelling a paused operation
    Given a long-running copy that I paused
    When I click its Cancel button
    Then the operation is cancelled
    And the progress window closes

  @java:MainWindowUiTest.noTimeLeftIsGuessedForAStalledOrPausedOperation
  Scenario: No time left is guessed for a stalled or paused operation
    Given a running copy whose progress has stalled, on a fake clock
    When 5 s pass
    Then its detail line shows neither a speed nor a time left
    When I pause it
    Then its detail line starts with "Paused" and has no time left

  @new
  Scenario: Short operations never show the progress window
    Given a file "a.txt" containing "a"
    When a copy of "a.txt" finishes within 350 ms
    Then no progress window was shown

  @new
  Scenario: Escape cancels the only operation; closing the window cancels all
    Given a long-running copy
    When I press "Escape" in the progress window
    Then the operation is cancelled
    Given two long-running copies
    When I close the progress window
    Then both are cancelled

  @java:MainWindowUiTest.cancelAllAndWaitStopsEveryRunningOperationAndItsCleanup
  Scenario: Quitting stops every operation and waits for its cleanup
    Given two long-running copies "quit1" and "quit2"
    When all operations are cancelled and waited for, up to 10 s
    Then both report stopped
    And the second file of "quit1" was never copied
    And no ".fileem-*.part" file is left

  @new
  Scenario: Closing the main window with operations running asks first
    Given a long-running copy
    When I close the main window
    Then a dialog asks whether to stop the running operations
    When I click "Cancel" in the dialog
    Then the main window stays open and the copy keeps running

  @new
  Scenario: Our own operations refresh every tab and tree showing a touched folder
    Given fileEm shows "to" on the left and "to" on the right
    When a copy into "to" finishes
    Then both lists show the copied file without waiting for the watcher
