@M5
Feature: What the preview shows for a file
  The kind of preview comes from the name; text is read up to 256 KB with binary sniffing,
  UTF-8 first, then Latin-1.

  @java:PreviewTest.kindsByName
  Scenario Outline: Preview kind by extension
    Then a <what> with extension "<ext>" previews as "<kind>"
    Examples:
      | what   | ext  | kind   |
      | folder |      | folder |
      | file   | png  | image  |
      | file   | jpeg | image  |
      | file   | psd  | psd    |
      | file   | java | text   |
      | file   | md   | text   |
      | file   | zip  | other  |
      | file   |      | other  |

  @java:PreviewTest.readsTextAndRefusesBinary
  Scenario: Text is read, binary is refused
    Given a file "a.txt" containing "hello\nwörld\n"
    Then reading "a.txt" as text gives "hello\nwörld\n", not truncated
    And a file with NUL bytes is not text
    And a file of control characters is not text
    And a folder is not text

  @java:PreviewTest.longFilesAreCutAtTheLimitWithoutBreakingACharacter
  Scenario: Long files are cut without breaking a character
    Given a file "long.txt" containing "ééé" in UTF-8
    When I read it as text with a limit of 5 bytes
    Then the text is "éé" and it says it was truncated

  @java:PreviewTest.nonUtf8TextFallsBackToLatin1AndTheBomIsDropped
  Scenario: Latin-1 fallback, BOM dropped, empty is text
    Then "café" written in Latin-1 reads as "café"
    And "hi" with a UTF-8 BOM reads as "hi"
    And an empty file is text
