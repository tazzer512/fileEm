@M3
Feature: Compress to ZIP and extract
  Archives are written to a temp file and renamed into place. Extracting unpacks into a temp
  folder, then renames it into place: never merging into an existing folder, a single top-level
  item not nested (Extract here). Entries that would escape the target, have invalid names, or
  grow past their declared size are skipped and reported. Links and special files are left out.

  @java:FileOperationTest.archiveNames
  Scenario: Archive names
    Then compressing "report.final.txt" makes "report.final.zip"
    And compressing the folder "my.folder" makes "my.folder.zip"
    And compressing a file and a folder together makes "Archive.zip"

  @java:FileOperationTest.compressAndExtractRoundTripsContentAndTimes
  Scenario: Compress and extract round-trip content and times
    Given the files:
      | path          | content |
      | src/a.txt     | alpha   |
      | src/d/b.txt   | beta    |
      | src/d/empty/  |         |
    When I compress "src/a.txt, src/d" in "src"
    Then "src/Archive.zip" exists and is the operation's result
    When I extract "src/Archive.zip" into "out"
    Then "out/Archive" holds the same files, contents and modification times (2 s precision)

  @java:FileOperationTest.extractingASingleTopLevelItemDoesNotNestItAndNeverOverwrites
  Scenario: Extract here: a single top-level item is not nested, and nothing is overwritten
    Given a zip "a.zip" holding "a.txt" containing "zipped"
    And a file "a.txt" containing "existing"
    When I extract "a.zip" here
    Then the file "a.txt" contains "existing"
    And the file "a (2).txt" contains "zipped"

  @java:FileOperationTest.extractingToAFolderAlwaysNestsAndNeverOverwrites
  Scenario: Extract to folder always nests and never merges
    Given a zip "a.zip" holding "a.txt" containing "zipped"
    And a folder "a"
    When I extract "a.zip" to a folder
    Then the file "a (2)/a.txt" contains "zipped"
    And "a" is still empty

  @java:FileOperationTest.extractRefusesEntriesThatEscapeTheTarget
  Scenario: Entries that would land outside the target are skipped
    Given a zip "evil.zip" with entries "../escape.txt", "/abs.txt" and "ok.txt"
    When I extract "evil.zip" into "out"
    Then "escape.txt" does not exist and no "abs.txt" was written outside "out"
    And "ok.txt" was extracted
    And the errors mention "../escape.txt"

  @java:FileOperationTest.corruptArchiveFailsWithoutLeavingAnything
  Scenario: A corrupt archive fails without leaving anything
    Given a file "bad.zip" containing "not a zip"
    When I extract "bad.zip" into "out"
    Then the errors mention "bad.zip"
    And "out" holds nothing
    And no temp folder is left

  @java:FileOperationTest.extractStopsAtTheDeclaredEntrySizeSoAZipBombCannotFillTheDisk
  Scenario: An entry is never written past its declared size
    Given a zip "bomb.zip" whose entry declares 10 bytes but inflates to 10 MB
    When I extract "bomb.zip" into "out"
    Then no extracted file is larger than 10 bytes
    And the errors mention the entry

  @java:FileOperationTest.oneFailingArchiveDoesNotStopTheOthers
  Scenario: One failing archive doesn't stop the others
    Given a file "bad.zip" containing "garbage"
    And a zip "good.zip" holding "g.txt" containing "g"
    When I extract "bad.zip, good.zip" into "out"
    Then "out/g.txt" exists
    And the errors mention "bad.zip"

  @java:FileOperationTest.extractSkipsEntriesWhoseNameIsNotAValidPath
  Scenario: Entries with invalid names are skipped
    Given a zip "odd.zip" with an entry whose name contains a NUL character and an entry "fine.txt"
    When I extract "odd.zip" into "out"
    Then "fine.txt" was extracted
    And the invalid entry is reported

  @java:FileOperationTest.archivesSkipLinksInsteadOfFollowingThem
  Scenario: Links are left out of archives
    Given a file "src/a.txt" containing "a"
    And a link "src/l" to "a.txt"
    When I compress "src" in <tmp>
    Then the archive holds "src/a.txt" but not "src/l"
    And the errors mention "l"

  @new
  Scenario: ZIP entry names in CP437 and UTF-8 are both read
    Given a zip with a CP437 name "café.txt" and a UTF-8 flagged name "naïve.txt"
    When I extract it into "out"
    Then "café.txt" and "naïve.txt" exist in the extracted folder
