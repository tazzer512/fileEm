@ui @M14
Feature: Bookmarks in the tree, drives and safely removing them
  Ctrl+D bookmarks the current folder; bookmarks show in their own tree section on both sides.
  Removable drives get an eject button; ejecting moves tabs off the whole drive, refuses while
  an operation uses it, and says when it can be unplugged. Tests use a fake ejector and fake
  drives.

  @java:MainWindowUiTest.ctrlDTogglesABookmarkShownInBothTrees
  Scenario: Ctrl+D toggles a bookmark shown in both trees
    Given a folder "Favourite"
    And fileEm is showing "Favourite" with the second side shown
    Then neither tree has a Bookmarks section
    When I press "Ctrl+D"
    Then both trees list the bookmark "Favourite"
    When I press "Ctrl+D"
    Then neither tree has a Bookmarks section

  @java:MainWindowUiTest.selectingABookmarkNavigatesTheActiveTab
  Scenario: Clicking a bookmark opens it in the active tab
    Given a file "dir/inside.txt" containing "x"
    And "dir" is bookmarked
    And fileEm is showing <tmp>
    When I click the bookmark "dir" in the tree
    Then the tab shows "dir"
    And the list shows "inside.txt"

  @java:MainWindowUiTest.bookmarkContextMenuRenamesMovesAndRemoves
  Scenario: The bookmark menu renames, moves and removes
    Given the folders "alpha" and "beta", bookmarked in that order
    And fileEm is showing <tmp>
    When I choose "Move up" in the menu of the bookmark "beta"
    Then the bookmarks are "beta, alpha"
    When I choose "Rename bookmark" in the menu of the bookmark "alpha"
    And I answer the dialog with "My Alpha"
    Then the tree lists the bookmarks "beta, My Alpha"
    When I choose "Remove bookmark" in the menu of the bookmark "beta"
    Then the tree lists the bookmarks "My Alpha"
    And the folder "beta" still exists

  @java:MainWindowUiTest.folderContextMenusOfferAddToBookmarks
  Scenario: Folder menus offer "Add to bookmarks"
    Given a folder "sub"
    And fileEm is showing <tmp>
    When I choose "Add to bookmarks" in the menu of "sub"
    Then "sub" is bookmarked
    And the menu of "sub" now offers "Remove from bookmarks"

  @java:MainWindowUiTest.manageDialogListsAndRemovesBookmarks
  Scenario: The Manage bookmarks window
    Given the folders "m1" and "m2", bookmarked in that order
    And fileEm is showing <tmp>
    When I press "Ctrl+Shift+B"
    Then the Manage bookmarks window lists 2 bookmarks
    When I move "m1" down there
    Then the bookmarks are "m2, m1"
    When I remove "m2" there
    Then 1 bookmark is left and the window's list shows 1

  @java:MainWindowUiTest.bookmarksSurviveARestart
  Scenario: Bookmarks survive a restart
    Given a folder "dir" bookmarked as "Kept"
    When fileEm restarts with the same session
    Then the tree lists the bookmark "Kept" for "dir"

  @java:MainWindowUiTest.onlyRemovableDrivesOfferEject
  Scenario: Only removable drives offer Eject
    Given a removable drive "stick" and a fixed drive "disk"
    And fileEm is showing <tmp>
    Then the menu of the drive "stick" offers "Eject"
    And the menus of the drive "disk" and of a plain folder don't
    And the tree row of "stick" has an eject button

  @java:MainWindowUiTest.ejectMovesTabsOffTheDriveFirstThenEjectsAndConfirms
  Scenario: Eject moves tabs off the drive first, then ejects and confirms
    Given a removable drive "stick" with a folder "stick/photos"
    And fileEm is showing "stick/photos"
    When I click the eject button of "stick"
    Then the tab has left the drive before the ejector runs
    And while ejecting the drive's menu shows Eject disabled
    And a dialog says "can now be safely removed"
    And the ejector was asked for "stick" once

  @java:MainWindowUiTest.theTreeStopsWatchingADriveWhileItIsEjected
  Scenario: The tree stops watching a drive while it is ejected
    Given a removable drive "stick" expanded in the tree
    Then the tree watches "stick"
    When I eject "stick"
    Then nothing under "stick" is watched when the ejector runs
    And a dialog says "can now be safely removed"

  @java:MainWindowUiTest.ejectIsRefusedWhileAnOperationUsesTheDrive
  Scenario: Eject is refused while an operation uses the drive
    Given a removable drive "stick"
    And a long-running copy into "stick"
    When I eject "stick"
    Then a dialog says "in use by a running file operation"
    And nothing was ejected
    And "stick" is not being ejected

  @java:MainWindowUiTest.ejectRemovesTheWholeDriveAndMovesTabsOffEveryPartition
  Scenario: Eject removes the whole drive and moves tabs off every partition
    Given a removable drive with partitions "photos" and "storage"
    And a tab showing a folder on "storage"
    When I eject "photos"
    Then the ejector was asked for "photos, storage" together
    And the tab left "storage" before the ejector ran
    And a dialog says "\"photos\" and \"storage\""

  @java:MainWindowUiTest.aFailedEjectShowsTheReasonAndCanBeRetried
  Scenario: A failed eject shows the reason and can be retried
    Given a removable drive "stick" whose ejector fails with "target is busy"
    When I eject "stick"
    Then a dialog says "The drive is in use."
    And "stick" can be ejected again

  @new
  Scenario: New drives appear on their own
    Given fileEm is showing <tmp>
    When a removable drive "new" is plugged in
    Then the tree lists "new" within 5 s
    When it is removed
    Then the tree no longer lists it

  @manual @new
  Scenario: Ejecting a real USB stick
    Given a USB stick with two partitions on Linux or a USB stick on Windows
    When I click its eject button
    Then both partitions are unmounted, the stick is powered off (Linux) and fileEm says it can be unplugged
