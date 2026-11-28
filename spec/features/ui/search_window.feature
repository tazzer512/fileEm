@ui @M13
Feature: The search window
  "Search in folder…" (folder, tree and empty-space menus) or Ctrl+Shift+F opens a window per
  search. Results stream in; they can be opened, shown in their folder and handled in place.

  @java:MainWindowUiTest.searchFromTheRightClickMenuFindsFilesInAllSubfolders
  Scenario: Search from the menu finds files in every folder below
    Given the files:
      | path                | content |
      | top.jpg             | x       |
      | Folder/photos.jpg   | x       |
      | a/b/Deep.JPG        | x       |
      | a/b/2019_09_08.txt  | x       |
      | a/b/song.mp3        | x       |
    And fileEm is showing <tmp>
    Then the tree folder menu, a selected folder's menu and the empty-space menu offer "Search in folder"
    And a selected file's menu doesn't
    When I choose "Search in folder" in the menu of empty space
    Then a search window for <tmp> is shown
    When I search for "*.jpg"
    Then the results are "a/b/Deep.JPG, Folder/photos.jpg, top.jpg"
    And the status starts with "3 items found"
    And the columns are "Name, Folder, Size, Type, Date modified"
    And the Folder column of "photos.jpg" says "Folder" and of "top.jpg" says "."
    When I search for "*.jpg *.JPG !top*"
    Then the results are "a/b/Deep.JPG, Folder/photos.jpg"
    When I search for "2019_09"
    Then the results are "a/b/2019_09_08.txt"
    When I choose "Open containing folder" for "2019_09_08.txt"
    Then the active tab shows "a/b" with "2019_09_08.txt" selected
    When I search for "*.jpg"
    And I double-click the result "top.jpg"
    Then the app asked to open "top.jpg"

  @java:MainWindowUiTest.theLastSearchPatternsAreOfferedInEveryWindowAndRemembered
  Scenario: The last patterns are offered in every window and remembered
    Given fileEm is showing <tmp>
    When I search for "*.jpg" and then "*.png" in one search window
    And I open another search window
    Then its pattern list is "*.png, *.jpg" and its field is empty
    When I pick "*.png" from the list
    Then it searches "*.png" at once and the list closes
    When fileEm restarts with the same session
    Then a new search window offers "*.png, *.jpg"

  @new
  Scenario: Alt+Down opens the pattern list
    Given a search window with history "*.txt"
    When I press "Alt+Down" in the pattern field
    Then the pattern list is open

  @java:MainWindowUiTest.searchResultsCanBeRenamedAndDeletedInPlace
  Scenario: Results can be renamed, deleted and copied in place
    Given the files "box/inner.txt, gone.txt, keep.txt, old.txt"
    And a search window for <tmp> showing all of them for "*"
    Then the results' menu offers "Open, Open containing folder, Cut, Copy, Copy path, Rename, Delete permanently, Properties"
    And it offers "Move to Trash" only where a Trash is supported
    When I select the result "old.txt" and press "F2" and answer "new"
    Then the result is "new.txt" and it is still selected
    When I rename the result "box" to "crate"
    Then every result exists on disk, "inner.txt" listed under "crate"
    When I select "gone.txt" and "crate" and press "Shift+Delete" and click "Cancel"
    Then "gone.txt" still exists and is still a result
    When I press "Shift+Delete" and click "Delete"
    Then "gone.txt", "crate" and "crate/inner.txt" leave the results
    And the status mentions "3 items removed"
    When I select "keep.txt" and press "Ctrl+C"
    Then the file clipboard holds "keep.txt"

  @java:MainWindowUiTest.ctrlShiftFSearchesTheCurrentFolderAndHiddenFilesFollowTheToggle
  Scenario: Ctrl+Shift+F searches the current folder; Hidden files follows the list's setting
    Given the files ".hidden/y.log, sub/.z.log, x.log"
    And fileEm is showing <tmp>
    When I press "Ctrl+Shift+F"
    Then a search window for <tmp> is shown
    And the main window's focus is not in a text field
    And its "Hidden files" box is off
    When I search for "*.log"
    Then the results are "x.log"
    When I tick "Hidden files" and search again
    Then the results are ".hidden/y.log, sub/.z.log, x.log"
    When I search for ""
    Then there are no results

  @new
  Scenario: Stop, Escape and closing halt a search; results are capped
    Given a folder tree with 60000 files
    And a search window for it
    When I search for "*" and press "Escape" after the first results
    Then the search stops and the found results stay listed
    When I search for "*" and let it run
    Then at most 50000 results are listed and the status says the search stopped there

  @new
  Scenario: Result sorting
    Given a search window with results
    When I click the "Size" header
    Then the results are sorted by size
    When I click it again
    Then the order is reversed

  @new
  Scenario: Unreadable folders are counted
    Given a folder "locked" that can't be read
    When I search <tmp> for "*"
    Then the status mentions 1 folder that couldn't be read
