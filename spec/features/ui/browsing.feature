@ui @M6
Feature: Browsing folders in the file list
  The main window opens on the home folder with a folder tree and a Details list. Folders come
  first, in natural order; navigation has history; the address bar shows breadcrumbs and takes a
  typed path; the filter box narrows the list.

  @java:MainWindowUiTest.startsWithTreeHeadersAndAHomeTab
  Scenario: The window starts on the home folder
    Given fileEm is started with an empty session
    Then the tab shows the home folder
    And the tree's sections are "Quick access, Computer" on Linux or "Quick access, This PC" on Windows
    And the second side is hidden

  @java:MainWindowUiTest.listsFoldersFirstInNaturalOrder
  Scenario: Folders first, then files, in natural order
    Given the files:
      | path     | content |
      | zdir/    |         |
      | adir/    |         |
      | b10.txt  | x       |
      | A.txt    | x       |
      | b2.txt   | x       |
    And fileEm is showing <tmp>
    Then the list shows "adir, zdir, A.txt, b2.txt, b10.txt"

  @java:MainWindowUiTest.sortingByAnyColumnKeepsFoldersOnTop
  Scenario: Sorting by any column keeps folders on top
    Given a folder "dir"
    And a file "small" of 1 bytes
    And a file "mid" of 100 bytes
    And a file "big" of 10000 bytes
    And fileEm is showing <tmp>
    When I click the "Size" column header
    Then the list shows "dir, small, mid, big"
    When I click the "Size" column header
    Then the list shows "dir, big, mid, small"
    And the session has "sort.column" = "size"

  @java:MainWindowUiTest.hiddenFilesToggleWithCtrlH
  Scenario: Ctrl+H shows and hides hidden files without reloading
    Given a file "visible" containing "x"
    And a hidden file ".hidden"
    And fileEm is showing <tmp>
    Then the list shows "visible"
    When I press "Ctrl+H"
    Then the list shows ".hidden, visible"
    When I press "Ctrl+H"
    Then the list shows "visible"

  @java:MainWindowUiTest.filterBoxNarrowsTheListAndEscapeClearsIt
  Scenario: The filter box narrows the list; Escape clears it
    Given the files "apple.txt, banana.txt, cherry.txt"
    And fileEm is showing <tmp>
    When I press "Ctrl+F"
    And I type "ban"
    Then the list shows "banana.txt"
    When I press "Escape"
    Then the list shows "apple.txt, banana.txt, cherry.txt"

  @new
  Scenario: Filter wildcards, status line and a new folder clearing it
    Given the files "a.txt, b.log, c.txt"
    And fileEm is showing <tmp>
    When I press "Ctrl+F"
    And I type "*.txt"
    Then the list shows "a.txt, c.txt"
    And the status line says "2 items (1 filtered out)"
    When I press "Down"
    Then the list has the keyboard focus
    When I open another folder
    Then the filter box is empty

  @java:MainWindowUiTest.enterOpensAFolderAndBackspaceReturnsWithItSelected
  Scenario: Enter opens, Backspace goes up selecting where we came from, Alt+Left/Right go through history
    Given a file "dir/inner/child.txt" containing "x"
    And fileEm is showing "dir"
    When I select "inner"
    And I press "Enter"
    Then the tab shows "dir/inner"
    And the list shows "child.txt"
    When I press "Backspace"
    Then the tab shows "dir"
    And "inner" is selected
    When I press "Alt+Left"
    Then the tab shows "dir/inner"
    When I press "Alt+Right"
    Then the tab shows "dir"

  @new
  Scenario: Alt+Up goes up too
    Given a folder "dir/inner"
    And fileEm is showing "dir/inner"
    When I press "Alt+Up"
    Then the tab shows "dir"

  @java:MainWindowUiTest.openingAFileInTestsIsRecordedInsteadOfLaunchingARealProgram
  Scenario: Enter on a file opens it with its program
    Given a file "note.txt" containing "x"
    And fileEm is showing <tmp>
    When I select "note.txt"
    And I press "Enter"
    Then the app asked to open "note.txt"

  @java:MainWindowUiTest.typedAddressNavigatesAndAFilePathSelectsTheFile
  Scenario: A typed address navigates; a file path selects the file
    Given a file "dir/target.txt" containing "x"
    And fileEm is showing <tmp>
    When I press "Ctrl+L"
    And I type the full path of "dir/target.txt" and press "Enter"
    Then the tab shows "dir"
    And "target.txt" is selected

  @java:MainWindowUiTest.navigatingToAFileOpensItsFolderWithTheFileSelected
  Scenario: Navigating to a file opens its folder with the file selected
    Given a file "dir/target.txt" containing "x"
    And fileEm is showing <tmp>
    When the active tab navigates to "dir/target.txt"
    Then the tab shows "dir"
    And "target.txt" is selected

  @new
  Scenario: The address bar resolves "~", relative paths and ".."; Escape cancels
    Given a folder "dir/sub"
    And fileEm is showing "dir"
    When I press "Ctrl+L" and type "sub" and press "Enter"
    Then the tab shows "dir/sub"
    When I press "Ctrl+L" and type ".." and press "Enter"
    Then the tab shows "dir"
    When I press "Ctrl+L" and type "~" and press "Enter"
    Then the tab shows the home folder
    When I press "Ctrl+L" and type "somewhere" and press "Escape"
    Then the address bar shows breadcrumbs again

  @new
  Scenario: A typed path that doesn't exist is reported and changes nothing
    Given fileEm is showing <tmp>
    When I press "Ctrl+L" and type "nope/nothing" and press "Enter"
    Then the status line says the folder can't be opened
    And the tab shows <tmp>

  @java:MainWindowUiTest.underscoresInFolderNamesShowInTheAddressBar
  Scenario: Underscores in names are shown as they are
    Given a folder "2019_09_08"
    And fileEm is showing "2019_09_08"
    Then the address bar has a crumb "2019_09_08"
    And menu items showing file names show underscores literally

  @new
  Scenario: Clicking a breadcrumb opens that folder
    Given a folder "a/b/c"
    And fileEm is showing "a/b/c"
    When I click the crumb "a"
    Then the tab shows "a"

  @new
  Scenario: Type-ahead selects the first name starting with what was typed
    Given the files "alpha.txt, beta.txt, bravo.txt"
    And fileEm is showing <tmp>
    When I type "br"
    Then "bravo.txt" is selected

  @new
  Scenario: Ctrl+R refreshes
    Given fileEm is showing <tmp>
    And watching is switched off for the test
    When a file "late.txt" is created outside fileEm
    And I press "Ctrl+R"
    Then the list shows "late.txt"

  @new
  Scenario: The status line counts items, hidden items and the selection
    Given the files "a.txt, b.txt"
    And a hidden file ".h"
    And fileEm is showing <tmp>
    Then the status line says "2 items (1 hidden)"
    When I select "a.txt"
    Then the status line mentions "1 selected"

  @new
  Scenario: Leaving a big folder before it finished loading stops reading it
    Given a folder "slow" whose listing blocks until released
    And fileEm is showing <tmp>
    When I open "slow" and then open "other" before it is listed
    Then the tab shows "other"
    And the listing of "slow" was cancelled and never shown

  @java:MainWindowUiTest.aRefreshRestoresALargeSelectionInOneChange
  Scenario: A refresh restores a big selection in one change
    Given 2000 files in "many"
    And fileEm is showing "many"
    When I press "Ctrl+A"
    And the folder is refreshed
    Then all 2000 files are still selected
    And the selection changed at most 3 times during the refresh
