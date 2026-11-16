@ui @M9
Feature: Right-click menus
  Menus on files, folders, empty space and the tree, built when they open. Quick access,
  bookmarks and drives in the tree are shortcuts: no cut, rename, delete or duplicate.

  @java:MainWindowUiTest.fileListContextMenuOpensOnItemsAndOnEmptySpace
  Scenario: The list's menu opens on items and on empty space
    Given a file "a.txt" containing "a"
    And fileEm is showing <tmp>
    When I right-click "a.txt"
    Then the menu is shown and offers "Rename"
    When I right-click empty space in the list
    Then the menu is shown and offers "Sort by"

  @java:MainWindowUiTest.fileAndFolderMenusOfferTheUsualActions
  Scenario: File and folder menus
    Given a file "a.txt", a zip "z.zip" and a folder "sub"
    And fileEm is showing <tmp>
    When I select "a.txt"
    Then the file menu offers "Open, Open in terminal, Show in file manager, Cut, Copy, Duplicate, Compress to ZIP, Rename, Move to Trash, Delete permanently, Copy path, Properties, Copy to other side, Move to other side"
    And it offers neither "Extract here" nor "Extract to folder"
    And it doesn't offer "Open in new tab"
    When I select "z.zip"
    Then the file menu offers "Extract here" and "Extract to folder"
    When I select "sub"
    Then the file menu offers "Open in new tab", "Open in other side", "Paste into folder" and "Add to bookmarks"
    When I select "a.txt, sub"
    Then "Rename" is disabled

  @java:MainWindowUiTest.emptySpaceMenuOffersNewSortAndHiddenFiles
  Scenario: The empty-space menu: New, Sort by, hidden files
    Given a file "a.txt" of 10 bytes
    And a file "b.txt" of 1 bytes
    And fileEm is showing <tmp>
    When I right-click empty space in the list
    Then the menu offers "Paste, Show hidden files, Refresh, Sort by, View, New, Open in terminal, Open in file manager, Copy path, Properties, Search in folder"
    When I choose "Sort by > Size" in the menu of empty space
    Then the list shows "b.txt, a.txt"
    When I choose "Sort by > Descending" in the menu of empty space
    Then the list shows "a.txt, b.txt"

  @java:MainWindowUiTest.newTextFileFromTheMenu
  Scenario: New text file
    Given fileEm is showing <tmp>
    When I choose "New > Text file" in the menu of empty space
    And I answer the dialog with "notes"
    Then the file "notes.txt" exists
    And "notes.txt" is selected

  @java:MainWindowUiTest.duplicateCompressAndExtractFromTheMenu
  Scenario: Duplicate, compress and extract
    Given a file "a.txt" containing "a.txt"
    And fileEm is showing <tmp>
    When I choose "Duplicate" in the menu of "a.txt"
    Then the file "a - Copy.txt" exists
    When I select "a.txt, a - Copy.txt"
    And I choose "Compress to ZIP" in the menu of "a.txt"
    Then "Archive.zip" is selected
    When I choose "Extract here" in the menu of "Archive.zip"
    Then "Archive" is selected
    And the file "Archive/a.txt" contains "a.txt"

  @java:MainWindowUiTest.extractToFolderNestsASingleItemInAFolderNamedAfterTheArchive
  Scenario: Extract to folder nests a single item in a folder named after the archive
    Given a file "a.txt" containing "a.txt"
    And fileEm is showing <tmp>
    When I choose "Compress to ZIP" in the menu of "a.txt"
    Then "a.zip" is selected
    When I delete "a.txt" outside fileEm
    And I choose "Extract to folder" in the menu of "a.zip"
    Then "a" is selected
    And the file "a/a.txt" contains "a.txt"

  @java:MainWindowUiTest.pasteIntoAFolderFromItsMenu
  Scenario: Paste into a folder from its menu
    Given a file "f.txt" containing "f"
    And a folder "target"
    And fileEm is showing <tmp>
    When I select "f.txt"
    And I press "Ctrl+C"
    And I choose "Paste into folder" in the menu of "target"
    Then the file "target/f.txt" exists

  @java:MainWindowUiTest.treeMenusProtectShortcutsAndVolumes
  Scenario: Tree menus protect shortcuts and drives
    Given a folder "dir"
    And fileEm is showing <tmp>
    Then the menu of the tree folder "dir" offers "Open in new tab, Cut, Copy, Paste into folder, Rename, Move to Trash, Delete permanently"
    And the menu of Quick access "Home" offers "Copy" and "Paste into folder"
    But it offers none of "Cut, Rename, Move to Trash, Delete permanently, Duplicate"
    And the menu of the system drive offers none of "Cut, Rename, Move to Trash, Delete permanently, Duplicate, Copy, Compress to ZIP"

  @java:MainWindowUiTest.renamingAFolderFromTheTreeMovesOpenTabsAndBookmarks
  Scenario: Renaming a folder in the tree moves open tabs and bookmarks along
    Given a folder "orig/inner"
    And "orig" is bookmarked
    And fileEm is showing "orig/inner"
    When I choose "Rename" in the menu of the tree folder "orig"
    And I answer the dialog with "renamed"
    Then the folder "renamed/inner" exists
    And the tab shows "renamed/inner"
    And "renamed" is bookmarked with the name "renamed"

  @java:MainWindowUiTest.deletingAFolderFromTheTree
  Scenario: Deleting a folder from the tree
    Given a folder "doomed"
    And fileEm is showing <tmp>
    When I choose "Delete permanently" in the menu of the tree folder "doomed"
    And I click "Delete" in the dialog
    Then the folder "doomed" does not exist

  @new
  Scenario: Right-click selection rules
    Given the files "a.txt, b.txt, c.txt"
    And fileEm is showing <tmp>
    When I select "a.txt, b.txt"
    And I right-click "b.txt"
    Then "a.txt, b.txt" is selected
    When I right-click "c.txt"
    Then "c.txt" is selected
    When I right-click empty space in the list
    Then nothing is selected

  @new
  Scenario: The menu key and Shift+F10 open the menu at the focused row
    Given a file "a.txt" containing "a"
    And fileEm is showing <tmp>
    When I select "a.txt"
    And I press "Shift+F10"
    Then the menu is shown for "a.txt"

  @new
  Scenario: Open in terminal, Show in file manager and Copy path
    Given a folder "sub"
    And fileEm is showing <tmp>
    When I choose "Open in terminal" in the menu of "sub"
    Then the app asked to open a terminal in "sub"
    When I choose "Show in file manager" in the menu of "sub"
    Then the app asked to reveal "sub"
    When I choose "Copy path" in the menu of "sub"
    Then the clipboard text is the full path of "sub"
