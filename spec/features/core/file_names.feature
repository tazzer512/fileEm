@M1
Feature: File names: free names, valid names, wildcard matching, paths
  The rules every command uses to pick a free name, check a typed name, match names with
  wildcards and compare paths.

  @java:FsUtilTest.uniqueNameReturnsWantedNameWhenFree
  Scenario: A free name is used as is
    Given a folder "dir"
    Then the free name for "dir/a.txt" is "dir/a.txt"

  @java:FsUtilTest.uniqueNameNumbersBeforeTheExtension
  Scenario: Taken names get a number before the extension
    Given the files:
      | path          | content |
      | dir/a.txt     | x       |
      | dir/a (2).txt | x       |
    Then the free name for "dir/a.txt" is "dir/a (3).txt"

  @java:FsUtilTest.uniqueNameCopySuffix
  Scenario: Copies are named "- Copy", then numbered
    Given a file "dir/a.txt" containing "x"
    Then the free copy name for "dir/a.txt" is "dir/a - Copy.txt"
    Given a file "dir/a - Copy.txt" containing "x"
    Then the free copy name for "dir/a.txt" is "dir/a - Copy (2).txt"

  @java:FsUtilTest.uniqueNameKeepsDotsInFolderNames
  Scenario: Folder names with dots are not split at the dot
    Given a folder "dir/v1.2"
    Then the free name for the folder "dir/v1.2" is "dir/v1.2 (2)"

  @java:FsUtilTest.uniqueNameDotFilesAreNotSplitAtTheLeadingDot
  Scenario: Dot files keep their whole name
    Given a file "dir/.bashrc" containing "x"
    Then the free name for "dir/.bashrc" is "dir/.bashrc (2)"

  @java:FsUtilTest.validateNameRejectsEmptyDotsAndSlashes
  Scenario Outline: Names that are never valid
    Then the name "<name>" is <verdict>
    Examples:
      | name             | verdict  |
      |                  | refused  |
      | .                | refused  |
      | ..               | refused  |
      | a/b              | refused  |
      | normal name.txt  | accepted |
      | .hidden          | accepted |

  @java:FsUtilTest.validateNameRejectsEmptyDotsAndSlashes
  Scenario: A name of only spaces is refused
    Then a name of three spaces is refused

  @windows @java:FsUtilTest.validateNameRejectsWindowsReservedCharactersOnWindows
  Scenario Outline: Characters and endings Windows refuses
    Then the name "<name>" is refused
    Examples:
      | name      |
      | a:b       |
      | a?        |
      | trailing. |
      | a\|b      |

  @windows @java:FsUtilTest.validateNameRejectsWindowsDeviceNamesOnWindows
  Scenario Outline: Windows device names
    Then the name "<name>" is <verdict>
    Examples:
      | name        | verdict  |
      | CON         | refused  |
      | nul.txt     | refused  |
      | COM1        | refused  |
      | lpt9.log    | refused  |
      | CONSOLE.txt | accepted |
      | com10       | accepted |
      | null        | accepted |

  @windows @java:FsUtilTest.validateNameRejectsWindowsDeviceNamesOnWindows
  Scenario: Control characters are refused on Windows
    Then a name containing a tab character is refused

  @java:FsUtilTest.nameMatcherPlainTextIsCaseInsensitiveContains
  Scenario: Text without wildcards matches anywhere in the name, ignoring case
    Given the name pattern "report"
    Then it matches "report.pdf" and "MY_REPORT"
    And it does not match "other"
    And an empty or missing pattern matches anything

  @java:FsUtilTest.nameMatcherWildcardsMatchTheWholeName
  Scenario: "*" and "?" match the whole name; other characters are literal
    Then the pattern "*.txt" matches "a.txt" but not "a.txt.bak"
    And the pattern "file?.log" matches "file1.log" but not "file12.log"
    And the pattern "a+b(*" matches "a+b(1)"

  @java:FsUtilTest.isSameOrInside
  Scenario: Same or inside compares whole path parts
    Then "a/b" is inside "a"
    And "a" is inside "a"
    And "a/x/../b" is inside "a"
    And "ab" is not inside "a"
    And "a" is not inside "a/b"

  @windows @new
  Scenario: Paths compare case-insensitively on Windows
    Then "A/B" is inside "a"

  @java:FsUtilTest.hiddenFollowsPlatformRules
  Scenario: Hidden files follow the platform's rules
    Given a file ".x" containing "x"
    And a file "x" containing "x"
    Then ".x" is hidden on Linux and "x" is not
    And no folder in <tmp> is a junction on Linux

  @windows @new
  Scenario: On Windows the hidden attribute hides a file
    Given a file "h.txt" containing "x" with the hidden attribute
    Then "h.txt" is hidden

  @java:FsUtilTest.displayNameOfRootIsItsPath
  Scenario: A root shows its whole path, anything else its name
    Then the display name of the file system root is its path
    And the display name of "dir/x" is "x"
