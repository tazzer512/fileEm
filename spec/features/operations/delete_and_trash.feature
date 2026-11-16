@M3
Feature: Deleting and moving to the Trash
  Deleting never follows links out of a folder, keeps going past failures, and reports what it
  could not delete. The Trash is never touched for real in tests.

  @java:FileOperationTest.deleteRemovesTreesAndReportsProgress
  Scenario: Deleting removes whole trees and reports progress
    Given the files:
      | path         | content |
      | d/a.txt      | a       |
      | d/s/b.txt    | b       |
    When I delete "d" permanently
    Then "d" does not exist
    And the operation reports full progress

  @linux @java:FileOperationTest.deleteContinuesPastFailuresAndKeepsWhatItCannotDelete
  Scenario: Deleting continues past failures
    Given the files:
      | path           | content |
      | d/locked/x.txt | x       |
      | d/free.txt     | f       |
    And the folder "d/locked" is read-only
    When I delete "d" permanently
    Then "d/free.txt" does not exist
    And "d/locked/x.txt" exists
    And the errors mention "x.txt"

  @java:FileOperationTest.deletingAFolderNeverFollowsLinksOutOfIt
  Scenario: Deleting a folder never follows links out of it
    Given a file "outside/keep.txt" containing "k"
    And a link "d/link" to "../outside"
    When I delete "d" permanently
    Then "d" does not exist
    And the file "outside/keep.txt" contains "k"

  @java:FileOperationTest.deletingALinkItselfKeepsItsTarget
  Scenario: Deleting a link keeps its target
    Given a file "t.txt" containing "t"
    And a link "l" to "t.txt"
    When I delete "l" permanently
    Then "l" does not exist
    And the file "t.txt" contains "t"

  @windows @new
  Scenario: Deleting a junction removes only the junction
    Given a folder "elsewhere" containing "x.txt"
    And a junction "j" to "elsewhere"
    When I delete "j" permanently
    Then "j" does not exist
    And "elsewhere/x.txt" exists

  @java:FileOperationTest.trashOfAMissingItemReportsAnErrorAndTouchesNothing
  Scenario: Trashing a missing item reports an error
    When I move "missing.txt" to the Trash
    Then the errors mention "missing.txt"
    And the real Trash was not touched

  @manual @new
  Scenario: Trash goes to the desktop's Trash / Recycle Bin
    Given a file "t.txt" on a real drive
    When I move it to the Trash
    Then it shows in Nautilus' Trash on Linux or in the Recycle Bin on Windows, restorable
