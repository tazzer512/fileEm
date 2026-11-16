@M4 @slow
Feature: Watching folders for changes
  Folders are keyed by real path: a folder opened through a link and directly shares one OS
  watch. Bursts are debounced. Reads never count as changes.

  @java:DirWatcherTest.notifiesOnChangesAndStopsAfterClose
  Scenario: Changes are reported until the watch is closed
    Given I watch the folder "w"
    When a file "w/new.txt" is created
    Then a change of "w" is reported within 15 s
    When I close the watch and create "w/later.txt"
    Then no further change is reported

  @java:DirWatcherTest.aFolderDeletedAndCreatedAgainIsWatchedAgain
  Scenario: A folder deleted and created again is watched again
    Given I watch the folder "w"
    When "w" is deleted and created again
    And a file "w/x.txt" is created
    Then a change of "w" is reported for the new folder

  @java:DirWatcherTest.aFolderWatchedThroughALinkAndDirectlyReportsToBoth
  Scenario: A folder watched through a link and directly reports to both
    Given a link "l" to "w"
    And I watch "l" and "w"
    When a file "w/a.txt" is created
    Then both watches report a change
    When I close the watch through "l" and create "w/b.txt"
    Then the direct watch still reports a change

  @java:DirWatcherTest.burstsOfChangesAreDebounced
  Scenario: Bursts are debounced
    Given I watch the folder "w"
    When 200 files are written into "w" quickly
    Then at most 5 changes are reported

  @new
  Scenario: Reading a file is not a change
    Given I watch the folder "w" holding "a.txt"
    When "w/a.txt" is opened and read
    Then no change is reported

  @new
  Scenario: Dropped OS events refresh every watched folder
    Given I watch the folders "w1" and "w2"
    When the OS reports that events were dropped
    Then both "w1" and "w2" are reported as changed

  @windows @new
  Scenario: A watched folder can still be renamed on Windows
    Given I watch the folder "w"
    When I rename "w" to "w2"
    Then the rename succeeds
