@M3
Feature: Name conflicts and keeping existing files intact
  A name conflict is answered Replace, Skip or Keep both, optionally "for all". An existing
  target is only replaced by a complete copy; a failure or cancel leaves the original intact.
  "Replace" moves the displaced item aside first and restores it if the replacement fails.

  @java:FileOperationTest.conflictResolutions
  Scenario Outline: Answers to a conflict
    Given a file "src/a.txt" containing "new"
    And a file "dst/a.txt" containing "old"
    When I copy "src/a.txt" into "dst" answering "<answer>"
    Then the file "dst/a.txt" contains "<a>"
    And "dst/a (2).txt" <kept>
    Examples:
      | answer    | a   | kept                   |
      | Skip      | old | does not exist         |
      | Keep both | old | exists containing "new" |
      | Replace   | new | does not exist         |

  @java:FileOperationTest.conflictResolutions
  Scenario: Cancelling at the conflict keeps the original
    Given a file "src/a.txt" containing "new"
    And a file "dst/a.txt" containing "old"
    When I copy "src/a.txt" into "dst" answering "Cancel"
    Then the operation is cancelled
    And the file "dst/a.txt" contains "old"
    And no ".fileem-*.part" file is left

  @java:FileOperationTest.applyToAllAsksOnlyOnce
  Scenario: "For all" asks only once
    Given the files "src/1.txt, src/2.txt, src/3.txt" also exist in "dst"
    When I copy them into "dst" answering "Skip" for all
    Then I was asked once

  @java:FileOperationTest.foldersMergeAndOnlyConflictingFilesAsk
  Scenario: Folders merge; only conflicting files ask
    Given the files:
      | path          | content |
      | src/d/a.txt   | new     |
      | src/d/b.txt   | b       |
      | dst/d/a.txt   | old     |
      | dst/d/c.txt   | c       |
    When I copy "src/d" into "dst" answering "Replace"
    Then I was asked once, about "a.txt"
    And "dst/d" holds "a.txt, b.txt, c.txt"

  @java:FileOperationTest.replacingAFolderWithAFileAndBack
  Scenario: A file can replace a folder and a folder a file
    Given a file "src/x" containing "file"
    And a folder "dst/x" containing "inner.txt"
    When I copy "src/x" into "dst" answering "Replace"
    Then "dst/x" is a file containing "file"
    Given a folder "src2/x" containing "inner.txt"
    When I copy "src2/x" into "dst" answering "Replace"
    Then "dst/x" is a folder holding "inner.txt"

  @java:FileOperationTest.cancellingDuringAnOverwriteKeepsTheOriginalIntact
  Scenario: Cancelling during an overwrite keeps the original intact
    Given a file "src/big.bin" of 50000000 bytes
    And a file "dst/big.bin" containing "original"
    When I copy "src/big.bin" into "dst" answering "Replace" and cancel halfway
    Then the file "dst/big.bin" contains "original"
    And no ".fileem-*.part" file is left

  @java:FileOperationTest.failedOverwriteKeepsTheOriginalIntact
  Scenario: A failed overwrite keeps the original intact
    Given a file "src/a.txt" that cannot be read
    And a file "dst/a.txt" containing "original"
    When I copy "src/a.txt" into "dst" answering "Replace"
    Then the operation reports an error about "a.txt"
    And the file "dst/a.txt" contains "original"
    And no ".fileem-*.part" file is left
