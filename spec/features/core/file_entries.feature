@M1
Feature: File entries and file types
  One row of the list: name, size, type, dates, extension, attributes. Reading a row costs one
  attribute call; the owner name is looked up only when asked for.

  @java:FileTypesTest.extensionIsLowercasedAndIgnoresLeadingAndTrailingDots
  Scenario Outline: Extensions
    Then the extension of <kind> "<name>" is "<ext>"
    Examples:
      | kind      | name          | ext |
      | file      | Photo.JPG     | jpg |
      | file      | a.tar.gz      | gz  |
      | file      | .bashrc       |     |
      | file      | trailing.     |     |
      | file      | noext         |     |
      | folder    | dir.with.dots |     |

  @java:FileTypesTest.categoriesAndDescriptions
  Scenario: Categories and type descriptions
    Then a folder has category "folder" and type "Folder"
    And "png" has category "image" and type "PNG Image"
    And "java" has category "code"
    And "unknownext" has category "file"
    And a file without extension has type "File"
    And "xyz" has type "XYZ File"

  @java:FileEntryTest.readsRegularFile
  Scenario: A regular file
    Given a file "Report.PDF" of 5 bytes modified at 1000000000000 ms since the epoch
    When I read the entry "Report.PDF"
    Then its name is "Report.PDF", size 5, not a folder, not a link
    And its extension is "pdf" and its category "pdf"
    And its modification time is 1000000000000 ms since the epoch

  @java:FileEntryTest.foldersHaveNoSize
  Scenario: A folder has no size
    Given a folder "sub"
    When I read the entry "sub"
    Then it is a folder with size -1, type "Folder" and extension ""

  @java:FileEntryTest.missingPathStillProducesARow
  Scenario: A path that vanished still gives a row
    When I read the entry "gone"
    Then its name is "gone", it has no modification time and its attributes are ""

  @linux @java:FileEntryTest.posixDotFilesAreHiddenAndAttributesShowPermissions
  Scenario: Dot files are hidden; attributes show permissions and owner
    Given a file ".secret" containing "x"
    When I read the entry ".secret"
    Then it is hidden
    And its attributes look like "-rw-r--r--  owner group"
    And the attributes of a folder start with "d"

  @windows @new
  Scenario: Windows attributes show the DOS flags
    Given a file "ro.txt" containing "x" with the read-only attribute
    When I read the entry "ro.txt"
    Then its attributes contain "R"

  @java:FileEntryTest.symlinksReportTheTargetAndBrokenLinksDoNotFail
  Scenario: Links show their target's details and broken links still read
    Given a file "t.txt" containing "abc"
    And a folder "d"
    And a link "l.txt" to "t.txt"
    And a link "dl" to "d"
    And a link "broken" to "missing"
    Then the entry "l.txt" is a link of size 3 whose attributes start with "l" on Linux
    And the entry "dl" is a folder of type "Folder link"
    And the entry "broken" is a link and not a folder

  @new
  Scenario: The owner is looked up only when needed
    Given a folder with 1000 files
    When the folder is listed for the Details view without the Attributes column
    Then no owner lookups were made
