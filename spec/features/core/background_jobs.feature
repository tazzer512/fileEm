@M2
Feature: Background jobs
  Short blocking I/O (listings, tree loads, free space, launching programs) runs off the UI
  thread, each job on its own thread so a hung network mount never delays another. Results
  arrive on the UI thread; cancelled jobs get no callback. File operations each get their own
  long-lived thread and all run in parallel.

  @java:BgTest.ioWorkRunsOnAVirtualThreadAndItsResultArrivesOnTheFxThread
  Scenario: I/O work runs off the UI thread and reports on it
    When an I/O job runs
    Then its work ran on a background thread
    And its result callback ran on the UI thread

  @java:BgTest.blockedIoJobsNeverDelayANewOne
  Scenario: Hung jobs never delay a new one
    Given 64 I/O jobs that block until released
    When another I/O job lists a folder
    Then its result "listed" arrives within 5 s
    And the blocked jobs are released afterwards

  @java:BgTest.cancellingAJobStopsItAndDropsItsResult
  Scenario: A cancelled job stops and never calls back
    Given an I/O job that loops checking for cancellation
    When I cancel it while it runs
    Then the job notices the cancel and stops
    And neither its success nor its error callback runs

  @java:BgTest.operationsRunInParallelOnTheirOwnPlatformThreads
  Scenario: Operations run in parallel, each on its own thread
    When 8 operations start that each wait for all the others to start
    Then all of them start within 15 s
    And each ran on a dedicated thread, not a pooled job thread
