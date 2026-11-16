@M2
Feature: Bookmarks and search history models
  Bookmarks: an ordered list of named folders, saved on every change. Search history: the last
  15 search patterns, newest first, without duplicates.

  @java:BookmarksTest.addUsesTheFolderNameAndIgnoresDuplicates
  Scenario: Adding uses the folder's name and ignores the same folder twice
    When I bookmark "Projects"
    Then the bookmarks are "Projects"
    And bookmarking "Projects" again is refused
    And bookmarking "x/../Projects" is refused as the same folder
    And "./Projects" counts as bookmarked

  @java:BookmarksTest.customNamesAreTrimmedAndBlankFallsBackToTheFolderName
  Scenario: Custom names are trimmed; a blank name means the folder's name
    Given the bookmarks "a" named "  Work  " and "b"
    Then the bookmarks are "Work, b"
    When I rename the bookmark "a" to "Renamed"
    Then the bookmarks are "Renamed, b"
    When I rename the bookmark "a" to "   "
    Then the bookmark of "a" is named "a"

  @java:BookmarksTest.removeAndMove
  Scenario: Removing and moving, clamped at both ends
    Given the bookmarks "a, b, c, d"
    When I move "b" down by 1
    Then the bookmarks are "a, c, b, d"
    When I move "a" down by 10
    Then the bookmarks are "c, b, d, a"
    When I move "b" up by 10
    Then the bookmarks are "b, c, d, a"
    When I remove "d"
    Then the bookmarks are "b, c, a"

  @java:BookmarksTest.everyChangeIsSavedImmediatelyAndRestoredInOrder
  Scenario: Every change is saved at once and restored in order
    Given the bookmarks "one" named "First" and "two"
    Then the session file was written without an explicit save
    When I move "two" up by 1 and load the bookmarks from the file
    Then the bookmarks are "two, First"
    When I remove "two" and load the bookmarks from the file
    Then the bookmarks are "First"

  @java:BookmarksTest.brokenEntriesInTheSessionAreSkipped
  Scenario: Broken entries in the session are skipped
    Given a session with bookmark entries without a path, with an empty path and one valid "ok"
    Then the bookmarks are "ok"

  @java:BookmarksTest.theListIsReadOnlyFromOutside
  Scenario: Bookmarks change only through the model
    Then the bookmark list handed out cannot be modified

  @java:BookmarksTest.relocateFollowsRenamedFoldersAndKeepsCustomNames
  Scenario: A renamed folder takes its bookmarks along
    Given the bookmarks "old", "old/inner" named "Custom" and "other"
    When the folder "old" is renamed to "new"
    Then the bookmarks are "new, Custom, other"
    And the bookmark "Custom" points at "new/inner"
    And "old" is no longer bookmarked

  @java:SearchHistoryTest.newestFirstAndAPatternUsedAgainMovesUp
  Scenario: Newest first; a pattern used again moves up
    When I search for "*.jpg", then "*.png", then "*.jpg"
    Then the history is "*.jpg, *.png"
    And blank patterns are not added

  @java:SearchHistoryTest.keepsTheLast15
  Scenario: Only the last 15 patterns are kept
    When I search for 20 different patterns
    Then the history holds the last 15, newest first

  @java:SearchHistoryTest.survivesARestartThroughTheSession
  Scenario: The history survives a restart
    When I search for "a" then "b"
    And the history is loaded again from the session
    Then the history is "b, a"
    And the session has "search.history.0" = "b"
