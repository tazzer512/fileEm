@ui @M12 @new
Feature: Checking and formatting JSON, XML, YAML and properties files in the preview
  C++ only (asked for 2026-12-07). The preview checks a JSON, XML, YAML or .properties file as it shows and while
  it is edited, and names the first problem with its line and column. Its format button shows the file formatted
  without changing it, formats and saves it, or formats the text being edited. Formatting keeps the file's own
  indentation and never changes what the file means.

  Scenario: A valid file is said to be valid, an invalid one names its first problem
    Given a file "good.json" containing:
      """
      {"a": 1}
      """
    And a file "bad.json" containing:
      """
      {
        "a": 1,
      }
      """
    And a file "bad.xml" containing "<a><b></a>"
    And a file "notes.txt" containing "{ not checked"
    And fileEm is showing <tmp> with the preview on
    When I select "good.json"
    Then the preview's check says "✓ Valid JSON"
    When I select "bad.json"
    Then the preview's check says "Line 2, column 9: A comma before '}' is not allowed"
    When I select "bad.xml"
    Then the preview's check says "Line 1, column 7: Expected </b> (opened on line 1) but found </a>"
    When I select "notes.txt"
    Then the preview has no check and no format button

  Scenario: The formatted view leaves the file as it is
    Given a file "a.json" containing:
      """
      {"a":[1,2],"b":{}}
      """
    And fileEm is showing <tmp> with the preview on
    When I select "a.json"
    And I choose "Formatted view" from the preview's format menu
    Then the preview's text is:
      """
      {
        "a": [
          1,
          2
        ],
        "b": {}
      }
      """
    And the file "a.json" contains:
      """
      {"a":[1,2],"b":{}}
      """
    When I choose "Formatted view" from the preview's format menu
    Then the preview's text is:
      """
      {"a":[1,2],"b":{}}
      """

  Scenario: Format and save writes the formatted file in its own indentation
    Given a file "a.json" containing:
      """
      {
          "a": 1, "b": [true,
      false]
      }
      """
    And fileEm is showing <tmp> with the preview on
    When I select "a.json"
    And I choose "Format and save" from the preview's format menu
    Then the file "a.json" contains:
      """
      {
          "a": 1,
          "b": [
              true,
              false
          ]
      }
      """
    And the preview's check says "✓ Valid JSON"

  Scenario: YAML and properties keep their comments when formatted
    Given a file "a.yaml" containing:
      """
      # settings
      top:
          list:
          -   one   # first
          -  two
      """
    And a file "a.properties" containing:
      """
      # comment
      a=1
      b :2
      """
    And fileEm is showing <tmp> with the preview on
    When I select "a.yaml"
    And I choose "Format and save" from the preview's format menu
    Then the file "a.yaml" contains:
      """
      # settings
      top:
          list:
          - one   # first
          - two
      """
    When I select "a.properties"
    And I choose "Format and save" from the preview's format menu
    Then the file "a.properties" contains:
      """
      # comment
      a = 1
      b = 2
      """

  Scenario: An invalid file is not formatted
    Given a file "bad.json" containing "[1,]"
    And fileEm is showing <tmp> with the preview on
    When I select "bad.json"
    And I choose "Format and save" from the preview's format menu
    Then the preview's check ends with "Not formatted: A comma before ']' is not allowed"
    And the file "bad.json" contains "[1,]"

  Scenario: The text being edited is checked as it is typed, formatted, and the formatting undone
    Given a file "a.json" containing "[1,2]"
    And fileEm is showing <tmp> with the preview on
    When I select "a.json"
    And I edit the previewed file
    And I type "x" at the end of the preview's text
    Then the preview's check says "Line 1, column 6: Unexpected 'x' after the end of the JSON value"
    When I press "Backspace" in the preview's text
    Then the preview's check says "✓ Valid JSON"
    When I choose "Format the text being edited" from the preview's format menu
    Then the preview's text is:
      """
      [
        1,
        2
      ]
      """
    When I press "Ctrl+Z" in the preview's text
    Then the preview shows the text "[1,2]"
    And the file "a.json" contains "[1,2]"
