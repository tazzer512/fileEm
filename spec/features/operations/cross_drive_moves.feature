@M3
Feature: Moves between drives
  A move between file systems copies, makes the copies durable, then deletes the sources. On
  Linux this is batched: finished copies queue their sources and every 1000 files / 1 GB / 15 s
  one syncfs flushes the destination, then that batch's sources are deleted (folders after their
  contents). If the flush fails each copy is fsynced alone; a copy that can't be flushed keeps
  its source. On Windows each copy is flushed (FlushFileBuffers) before its source goes.
  Tests force copy-style moves and stand in for the flush.

  Background:
    Given moves are forced to copy as between drives

  @linux @java:FileOperationTest.aMoveBetweenDrivesFlushesInBatchesAndDeletesSourcesOnlyAfterEachFlush
  Scenario: Sources are deleted only after the flush of their batch
    Given 2500 small files in "src"
    And a stand-in flush that records which sources still existed when it ran
    When I move "src" into "dst"
    Then the flush ran 3 times
    And at each flush every source of that batch still existed
    And afterwards "src" does not exist and "dst/src" holds 2500 files

  @linux @java:FileOperationTest.whenTheBatchFlushFailsEveryCopyIsFsyncedBeforeItsSourceGoes
  Scenario: A failing batch flush falls back to one flush per file
    Given 10 small files in "src"
    And a stand-in flush that fails
    When I move "src" into "dst"
    Then every copy was fsynced before its source was deleted
    And "src" does not exist

  @java:FileOperationTest.withoutBatchingEachMovedFileIsFsyncedAndMovedAsBefore
  Scenario: Without batching every moved file is flushed alone
    Given batching is unavailable
    And 5 small files in "src"
    When I move "src" into "dst"
    Then each copy was flushed before its source was deleted
    And "dst/src" holds 5 files

  @linux @java:FileOperationTest.cancellingABatchedMoveLosesNothingAndRemovesOnlyFlushedSources
  Scenario: Cancelling a batched move loses nothing
    Given 50 small files in "src"
    When I move "src" into "dst" and cancel it after 20 files
    Then the finished copies were flushed and only their sources removed
    And every file exists in "src" or in "dst/src", byte for byte
    And no ".fileem-*.part" file is left
