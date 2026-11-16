@ui @M10
Feature: Drag and drop, and the selection box
  Files are dragged by their icon or name; a press elsewhere draws a selection box. Every drop
  asks Move (default) / Copy / Cancel, after the drag has completely ended. Drops onto the
  dragged items themselves, or where they already are, are refused.

  @java:MainWindowUiTest.dragAFileOntoAFolderRow
  Scenario: Drag a file onto a folder row and move it
    Given a file "drag.txt" containing "d"
    And a folder "into"
    And fileEm is showing <tmp>
    When I drag "drag.txt" by its name onto "into"
    And I click "Move" in the drop question
    Then the file "into/drag.txt" exists
    And the file "drag.txt" does not exist

  @java:MainWindowUiTest.choosingCopyAfterADropKeepsTheOriginal
  Scenario: Copy keeps the original
    Given a file "keep.txt" containing "k"
    And a folder "into"
    And fileEm is showing <tmp>
    When I drag "keep.txt" by its name onto "into"
    And I click "Copy" in the drop question
    Then the file "into/keep.txt" exists
    And the file "keep.txt" exists

  @java:MainWindowUiTest.cancellingTheDropQuestionLeavesEverythingAlone
  Scenario: Cancel leaves everything alone
    Given a file "stay.txt" containing "s"
    And a folder "into"
    And fileEm is showing <tmp>
    When I drag "stay.txt" by its name onto "into"
    And I click "Cancel" in the drop question
    Then no operation was started
    And the file "stay.txt" exists
    And the file "into/stay.txt" does not exist

  @java:MainWindowUiTest.theDropQuestionWaitsUntilOurOwnDragHasCompletelyEnded
  Scenario: The drop question waits until our own drag has completely ended
    Given an internal drop whose drag has not reported its end yet
    Then the drop question is not asked yet
    When the drag reports its end
    Then the drop question is asked once
    And a drop from another application is asked right after the drop
    And a drop whose drag never reports its end is asked after 2 s

  @new
  Scenario: Drops are refused onto the dragged items or where they already are
    Given a folder "a" and a file "a/x.txt" containing "x"
    And fileEm is showing "a"
    Then dragging "x.txt" onto empty space of the same list is refused
    And dragging the folder "a" from the tree onto itself is refused

  @new
  Scenario: Drag between sides, tabs and the tree
    Given a file "l/f.txt" containing "f"
    And a folder "r"
    And fileEm shows "l" on the left and "r" on the right
    When I drag "f.txt" onto empty space of the right list
    And I click "Move" in the drop question
    Then the file "r/f.txt" exists
    When I drag "f.txt" from the right list onto the tree folder "l"
    And I click "Move" in the drop question
    Then the file "l/f.txt" exists

  @new
  Scenario: Several selected files drag together
    Given the files "a.txt, b.txt" and a folder "into"
    And fileEm is showing <tmp>
    When I select "a.txt, b.txt"
    And I drag "b.txt" by its name onto "into"
    And I click "Move" in the drop question
    Then "into" holds "a.txt, b.txt"

  @manual @new
  Scenario: Drag and drop with other applications
    Given fileEm and the desktop's file manager side by side
    When I drag a file from the file manager onto a fileEm folder and choose Move
    Then the file is copied, then its original is deleted by fileEm after the copy succeeded
    When I drag a file from fileEm onto the file manager
    Then the file manager receives it

  @java:MainWindowUiTest.draggingFromTheSizeColumnDrawsABoxThatSelectsRows
  Scenario: Dragging from outside a name draws a selection box
    Given the files "a.txt, b.txt, c.txt, d.txt"
    And fileEm is showing <tmp>
    When I press on the Size cell of "a.txt" and drag to "c.txt" without releasing
    Then the selection box is shown
    And "a.txt, b.txt, c.txt" is selected
    When I release the mouse
    Then the selection box is hidden
    And "a.txt, b.txt, c.txt" is selected
    And no file was moved

  @java:MainWindowUiTest.boxFromEmptySpaceSelectsUpwardsAndShiftAddsToTheSelection
  Scenario: A box from empty space selects upwards; Shift adds
    Given the files "a.txt, b.txt, c.txt, d.txt"
    And fileEm is showing <tmp>
    When I select "a.txt"
    And I hold "Shift" and drag a box from below the last row up into "c.txt"
    Then "a.txt, c.txt, d.txt" is selected
    And the list keeps the keyboard focus

  @new
  Scenario: Ctrl toggles with the box, and the list scrolls while dragging past its edge
    Given 200 files
    And fileEm is showing <tmp>
    When I drag a box from empty space below the rows past the top edge of the list
    Then the list scrolls up while I hold the mouse there
    And the box keeps its anchor in the content
