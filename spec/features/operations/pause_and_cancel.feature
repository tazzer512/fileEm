@M3
Feature: Pausing and cancelling operations
  Pause stops at the next item or 16 MB chunk; resume continues there. Cancel stops cleanly:
  no partial files. Waiting for a stopped operation returns only after its cleanup.

  @java:FileOperationTest.aPausedOperationWaitsAndThenFinishesOnResume
  Scenario: A paused operation waits, then finishes on resume
    Given a copy of 3 files that is paused before it starts
    When it runs
    Then it is waiting while paused and has copied nothing
    When I resume it
    Then it finishes and all 3 files are copied

  @java:FileOperationTest.pausingStopsBetweenItemsAndResumeContinuesWithTheNextOne
  Scenario: Pause stops between items
    Given a copy of "1.txt, 2.txt, 3.txt"
    When I pause it right after "1.txt" is copied
    Then "2.txt" is not copied while it is paused
    When I resume it
    Then "2.txt" and "3.txt" are copied

  @java:FileOperationTest.cancellingAPausedOperationStopsItAndLeavesNoPartialFiles
  Scenario: Cancelling a paused operation leaves no partial files
    Given a copy of a 50 MB file paused halfway
    When I cancel it
    Then it is cancelled
    And the target file does not exist
    And no ".fileem-*.part" file is left

  @java:FileOperationTest.awaitStoppedReturnsOnlyAfterTheCancelledWorkerCleanedUp
  Scenario: Waiting for a cancelled operation returns after its cleanup
    Given a copy of a 50 MB file that is running
    When I cancel it and wait until it stopped
    Then no ".fileem-*.part" file is left at the moment the wait returns

  @java:FileOperationTest.anOperationCancelledBeforeItStartedCountsAsStopped
  Scenario: An operation cancelled before it started counts as stopped
    Given a copy that has not started
    When I cancel it
    Then waiting until it stopped returns at once
