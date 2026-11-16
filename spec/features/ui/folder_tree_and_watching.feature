@ui @M6
Feature: The folder tree follows the tab, and lists follow the disk
  The tree shows Quick access and the drives, loads folders lazily, marks the tab's folder (boxed,
  its path bold) and folds branches it opened for earlier folders. Folder contents follow the
  disk through the watcher; a refresh never swallows a navigation.

  @java:MainWindowUiTest.treeFollowsTheTabAndClicksInTheTreeNavigate
  Scenario: The tree follows the tab; clicking the tree navigates
    Given a folder "a/b"
    And fileEm is showing "a/b"
    Then the tree's selected folder is "a/b"
    When I click "Home" in the tree's Quick access
    Then the tab shows the home folder

  @java:MainWindowUiTest.treeMarksTheCurrentFolderAndFoldsAwayBranchesItOpenedBefore
  Scenario: The tree marks the current folder and folds branches it opened itself
    Given the folders "a/b/c", "x/y" and "x/z"
    And the tree has <tmp> and "x" expanded by the user
    And fileEm is showing "a/b/c"
    Then the tree marks "a/b/c" as current and "a", "a/b" as on its path
    And the marks stay while the file list has the focus
    When the tab opens "x/y"
    Then the tree marks "x/y" as current
    And "a" was folded again because the tree opened it
    And "x" is still expanded
    When I expand "a" myself and open "x" and then "x/z"
    Then "a" and "x" stay expanded
    And the tree's selected folder is "x/z"

  @java:MainWindowUiTest.theTreeScrollsToTheCurrentFolderWhenTheWindowAppears
  Scenario: The tree scrolls to the current folder when the window appears
    Given 60 folders "a00" … "a59" with "a59/deep" inside
    And a session whose tab shows "a59/deep"
    When fileEm starts
    Then the tree row of "a59/deep" is in view

  @java:MainWindowUiTest.theTreeScrollsToTheFolderWhenItIsOpenedAgainButNotAfterAClickInTheTree
  Scenario: Opening a folder again scrolls the tree to it, a click in the tree doesn't move it
    Given 60 folders "a00" … "a59"
    And fileEm is showing "a30"
    When I scroll the tree away from "a30"
    And I open "a30" again from the file list
    Then the tree row of "a30" is in view
    When I click the partly shown last row "a59" in the tree
    Then the tab shows "a59"
    And the tree did not scroll

  @java:MainWindowUiTest.aDeepFolderIsScrolledIntoViewSideways
  Scenario: A deep folder is scrolled into view sideways
    Given a folder 25 levels deep
    And the tree is 200 px wide
    When fileEm shows the deepest folder
    Then the deepest folder's name starts inside the tree's visible width

  @java:MainWindowUiTest.rightClickInTheTreeShowsAMenuWithoutNavigating
  Scenario: Right-click in the tree opens a menu without navigating
    Given the folders "dir" and "other"
    And fileEm is showing "dir"
    When I right-click "other" in the tree
    Then the tab shows "dir"
    And the tree's selected folder is "dir"
    And the menu offers "Open in new tab"
    And "other" is outlined while the menu is open
    When the menu closes
    Then the outline is gone

  @java:MainWindowUiTest.externalChangesAppearAutomatically
  Scenario: Changes made by other programs appear on their own
    Given a file "first.txt" containing "x"
    And fileEm is showing <tmp>
    When "first.txt" is deleted and "second.txt" is created outside fileEm
    Then the list shows "second.txt"

  @java:MainWindowUiTest.aChangeRightAfterTheListingIsNotLost
  Scenario: A change right after the listing is not lost
    Given a folder "d" whose listing is held after it was read
    And fileEm opens "d"
    When "d/late.txt" is created while the listing is held
    And the listing is released
    Then the list shows "late.txt"

  @java:MainWindowUiTest.anExpandedTreeFolderFollowsTheDiskWhileTheTabShowsAnother
  Scenario: An expanded tree folder follows the disk while the tab shows another
    Given the folders "ta" and "tx/old"
    And fileEm is showing "ta" with "tx" expanded in the tree
    When "tx/old" is renamed to "tx/new" outside fileEm
    Then the tree shows "new" under "tx"
    When I collapse "tx" and "tx/later" is created
    And I expand "tx" again
    Then the tree shows "later, new" under "tx"

  @java:MainWindowUiTest.aWatcherRefreshDoesNotSwallowANavigationThatIsStillLoading
  Scenario: A watcher refresh does not swallow a navigation still loading
    Given a folder "a" holding "one.txt" and "b" holding "two.txt"
    And fileEm is showing "a"
    When the tab opens "b" and a watcher refresh of "a" arrives in the same moment
    Then the tab shows "b"
    And the list shows "two.txt"

  @java:MainWindowUiTest.aNavigationThatCancelsARefreshKeepsTheWatcherRefreshing
  Scenario: A navigation that cancels a refresh keeps the watcher working
    Given fileEm is showing "a" while a refresh of "a" is still listing
    When the tab opens "b", cancelling the refresh
    And "b/new.txt" is created outside fileEm
    Then the list shows "new.txt"

  @new
  Scenario: A vanished folder opens its nearest existing parent
    Given a folder "a/b/c"
    And fileEm is showing "a/b/c"
    When "a/b" is deleted outside fileEm
    Then the tab shows "a"

  @new
  Scenario: Quick access lists the user's folders, localized on Linux
    Given the XDG user dirs name the documents folder "Dokumente"
    When fileEm starts
    Then Quick access lists "Home, Desktop, Dokumente, Downloads, Music, Pictures, Videos" where they exist

  @new
  Scenario: Drives show their free space
    When fileEm starts
    Then every drive in the tree shows its free space
