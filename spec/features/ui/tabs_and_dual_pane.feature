@ui @M8
Feature: Tabs and the second side
  Each side has tabs. F9 shows a second side (Commander style); Tab switches sides; F5 / F6 copy
  or move the selection to the other side (the target is editable). The F-key bar has buttons
  for the same keys.

  @java:MainWindowUiTest.ctrlTOpensAndCtrlWClosesTabsButNeverTheLastOne
  Scenario: Ctrl+T opens and Ctrl+W closes tabs, never the last one
    Given fileEm is showing <tmp>
    Then the left side has 1 tab
    When I press "Ctrl+T"
    Then the left side has 2 tabs
    When I press "Ctrl+W"
    Then the left side has 1 tab
    When I press "Ctrl+W"
    Then the left side has 1 tab

  @new
  Scenario: Tab bar: middle-click closes, the tab menu duplicates, moves and closes others
    Given fileEm is showing <tmp> in 3 tabs
    When I middle-click the second tab
    Then the left side has 2 tabs
    When I choose "Duplicate tab" in the tab menu of the first tab
    Then the left side has 3 tabs
    When I choose "Close other tabs" in the tab menu of the first tab
    Then the left side has 1 tab
    When I choose "Open in other side" in the tab menu of the first tab
    Then the second side is shown with a tab on <tmp>

  @new
  Scenario: Tabs can be dragged into another order
    Given fileEm is showing tabs on "a, b, c"
    When I drag the tab "c" before "a"
    Then the tabs are "c, a, b" and "c" is still the shown tab

  @java:MainWindowUiTest.f9OpensTheSecondSideAndTabSwitches
  Scenario: F9 shows the second side and Tab switches sides
    Given fileEm is showing <tmp>
    When I press "F9"
    Then the second side is shown
    And the left side is active
    When I press "Tab"
    Then the right side is active
    When I press "Tab"
    Then the left side is active
    When I press "F9"
    Then the second side is hidden

  @java:MainWindowUiTest.f5CopiesAndF6MovesToTheOtherSide
  Scenario: F5 copies and F6 moves to the other side
    Given a file "from/copy.txt" containing "c"
    And a file "from/move.txt" containing "m"
    And a folder "to"
    And fileEm shows "from" on the left and "to" on the right
    When I select "copy.txt"
    And I press "F5"
    And I click "OK" in the dialog
    Then the file "to/copy.txt" exists
    And the file "from/copy.txt" exists
    When I select "move.txt"
    And I press "F6"
    And I click "OK" in the dialog
    Then the file "to/move.txt" exists
    And the file "from/move.txt" does not exist
    And the right list shows "copy.txt, move.txt"
    And the left list shows "copy.txt"

  @new
  Scenario: The F5 target can be edited
    Given a file "from/a.txt" containing "a"
    And a folder "elsewhere"
    And fileEm shows "from" on the left and "to" on the right
    When I select "a.txt"
    And I press "F5"
    And I answer the dialog with the full path of "elsewhere"
    Then the file "elsewhere/a.txt" exists

  @java:MainWindowUiTest.copyAndMoveToTheOtherSideNeedTheDualPane
  Scenario: Copy and move to the other side need the second side
    Given a file "a.txt" containing "a"
    And fileEm is showing <tmp>
    When I select "a.txt"
    Then "Copy to other side" and "Move to other side" are disabled in the file menu
    And the F-key bar's F5 and F6 are disabled
    When I press "F5"
    Then no dialog opens
    And the list shows "a.txt"
    When I press "F9"
    Then "Copy to other side" and "Move to other side" are enabled in the file menu
    And the F-key bar's F5 and F6 are enabled
    When I press "F9"
    Then the F-key bar's F5 and F6 are disabled

  @new
  Scenario: The F-key bar buttons do what their keys do
    Given a file "a.txt" containing "a"
    And fileEm is showing <tmp>
    When I select "a.txt"
    And I click the F-key bar's "F2 Rename"
    And I answer the dialog with "b"
    Then the file "b.txt" exists
    And the list has the keyboard focus

  @java:MainWindowUiTest.bothFileListsStayVisibleInANarrowDualPaneWindow
  Scenario: Both lists stay usable in a narrow window
    Given fileEm is showing <tmp> with the second side shown
    When the window is made 640 px wide
    Then each side's file list is at least 150 px wide

  @new
  Scenario: A press anywhere in a side activates it
    Given fileEm is showing "a" on the left and "b" on the right
    When I click empty space in the right list
    Then the right side is active
    And commands act on "b"

  @new
  Scenario: New tabs open in the current folder and view
    Given fileEm is showing "a" in the "Tiles" view
    When I press "Ctrl+T"
    Then the new tab shows "a" in the "Tiles" view
