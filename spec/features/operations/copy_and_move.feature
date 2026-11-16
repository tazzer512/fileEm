@M3
Feature: Copying and moving files safely
  Copies are written to a hidden temp sibling (".fileem-<random>.part"), size-checked, then renamed
  into place. Links are copied as links, never followed. Same-drive moves are renames;
  cross-drive moves delete a source only after its copy is safely on disk. After every scenario
  here no ".fileem-*.part" file is left anywhere under <tmp>.

  @java:FileOperationTest.copiesTreesByteForByteAndKeepsModificationTimes
  Scenario: A copied tree is identical, with the same modification times
    Given the files:
      | path              | content |
      | src/a.txt         | alpha   |
      | src/sub/b.bin     | 1 MB of random bytes |
      | src/sub/empty/    |         |
    And a folder "dst"
    When I copy "src" into "dst"
    Then "dst/src" has the same files, bytes and modification times as "src"
    And the operation reports full progress and no errors

  @new
  Scenario: Files over 8 MB are copied in chunks with progress
    Given a file "big.bin" of 20000000 bytes
    And a folder "dst"
    When I copy "big.bin" into "dst"
    Then the operation reported progress at least 3 times before finishing
    And "dst/big.bin" equals "big.bin"

  @linux @java:FileOperationTest.copyKeepsPosixPermissionsOnBothCopyPaths
  Scenario: Permissions are kept for small and big files
    Given a file "small.sh" with permissions "rwxr-x---"
    And a file "big.sh" of 9000000 bytes with permissions "rwxr-x---"
    When I copy both into "dst"
    Then both copies have permissions "rwxr-x---"

  @java:FileOperationTest.copyIntoSameFolderMakesACopyName
  Scenario: Copying into the same folder makes "- Copy"
    Given a file "a.txt" containing "x"
    When I copy "a.txt" into <tmp>
    Then the file "a - Copy.txt" contains "x"

  @java:FileOperationTest.copyFolderIntoItselfIsRefused
  Scenario: A folder can't be copied into itself
    Given a file "f/x.txt" containing "x"
    When I copy "f" into "f"
    Then the operation fails with an error about copying into itself
    And "f" holds only "x.txt"

  @linux @java:FileOperationTest.copyingOrMovingAFolderIntoItselfThroughALinkIsRefused
  Scenario: Copying or moving into itself through a link is refused
    Given a file "f/x.txt" containing "x"
    And a link "f/inside" to "f"
    When I copy "f" into "f/inside"
    Then the operation fails with an error about copying into itself
    When I move "f" into "f/inside"
    Then the operation fails and "f/x.txt" still exists

  @linux @java:FileOperationTest.copyingOrMovingAFolderIntoItselfIsRefusedWhenTheSourcePathGoesThroughALink
  Scenario: The source's own path through a link is resolved too
    Given a file "real/f/x.txt" containing "x"
    And a link "via" to "real"
    When I copy "via/f" into "real/f"
    Then the operation fails with an error about copying into itself
    And no folder was created inside "real/f"

  @linux @java:FileOperationTest.specialFilesAreSkippedInsteadOfHanging
  Scenario: Special files are skipped with an error instead of blocking
    Given a FIFO "src/pipe" and a file "src/a.txt" containing "a"
    When I copy "src" into "dst"
    Then "dst/src/a.txt" exists
    And "dst/src/pipe" does not exist
    And the errors mention "pipe"

  @java:FileOperationTest.symlinksAreCopiedAsLinks
  Scenario: Links are copied as links
    Given a file "target.txt" containing "t"
    And a link "src/l" to "../target.txt"
    And a link "src/dl" to "../srcdir"
    When I copy "src" into "dst"
    Then "dst/src/l" is a link to "../target.txt"
    And "dst/src/dl" is a link, not a copied folder

  @windows @new
  Scenario: Junctions are never descended into when copying
    Given a folder "elsewhere" containing "x.txt"
    And a junction "src/j" to "elsewhere"
    When I copy "src" into "dst"
    Then "dst/src/j" does not exist
    And the errors mention "j"

  @java:FileOperationTest.moveOnTheSameFileSystemRenamesWithoutCopying
  Scenario: A move on the same drive is a rename
    Given a file "src/a.txt" containing "a"
    And a folder "dst"
    When I move "src" into "dst"
    Then "dst/src/a.txt" has the same file identity as the original "src/a.txt"
    And "src" does not exist

  @java:FileOperationTest.moveMergesAndKeepsSourcesThatWereSkipped
  Scenario: Moving into an existing folder merges and keeps skipped sources
    Given the files:
      | path         | content |
      | src/d/a.txt  | new a   |
      | src/d/b.txt  | new b   |
      | dst/d/a.txt  | old a   |
    When I move "src/d" into "dst" answering "Skip" to every conflict
    Then the file "dst/d/b.txt" contains "new b"
    And the file "dst/d/a.txt" contains "old a"
    And the file "src/d/a.txt" contains "new a"
    And "src/d/b.txt" does not exist

  @java:FileOperationTest.moveWithOverwriteReplacesAndRemovesTheSource
  Scenario: Move with Replace replaces the target and removes the source
    Given a file "src/a.txt" containing "new"
    And a file "dst/a.txt" containing "old"
    When I move "src/a.txt" into "dst" answering "Replace"
    Then the file "dst/a.txt" contains "new"
    And "src/a.txt" does not exist

  @java:FileOperationTest.moveIntoOwnFolderOrSameFolderDoesNothing
  Scenario: Moving into its own folder, or into itself, changes nothing
    Given a file "d/a.txt" containing "a"
    When I move "d/a.txt" into "d"
    Then the file "d/a.txt" contains "a"
    When I move "d" into "d"
    Then the file "d/a.txt" contains "a"

  @java:FileOperationTest.movingAFileOntoItselfThroughAnotherPathIsRefused
  Scenario: Moving a file onto itself through another path is refused
    Given a file "real/a.txt" containing "a"
    And a link "alias" to "real"
    When I move "real/a.txt" into "alias" answering "Replace"
    Then the operation reports an error
    And the file "real/a.txt" contains "a"

  @java:FileOperationTest.notEnoughSpaceFailsBeforeWritingAnything
  Scenario: Not enough free space fails before writing anything
    Given a target drive with less free space than "src" needs
    When I copy "src" into the target
    Then the operation fails with an error about free space
    And nothing was written to the target

  @new
  Scenario: Drive roots are refused for move, delete and trash
    Then moving the file system root is refused
    And deleting the file system root is refused
    And trashing the file system root is refused
