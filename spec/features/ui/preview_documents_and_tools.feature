@ui @M12 @new
Feature: Log levels, Office files, archives, certificates, the Tools menu and Tab in the preview
  C++ only (asked for 2026-12-08). A log file's level box shows the lines at exactly the chosen level. The rotate
  buttons show only for pictures. PowerPoint and Excel files show as rich text like Word documents, an archive shows
  the folders and files in it, and a certificate shows its details decoded with its text a click away. The toolbar's
  Tools menu opens a Base64 tool. Tab goes round the tree and the files from the docked preview too, but not while
  the preview is being edited.

  Scenario: The level box shows only the lines at the chosen level
    Given a file "app.log" containing:
      """
      INFO start
      ERROR boom
          at Main.run
      WARN slow
      INFO end
      """
    And fileEm is showing <tmp> with the preview on
    When I select "app.log"
    And I pick "Error" in the preview's level box
    Then the preview's text is:
      """
      ERROR boom
          at Main.run
      """
    When I pick "Info" in the preview's level box
    Then the preview's text is:
      """
      INFO start
      INFO end
      """
    When I pick "All" in the preview's level box
    Then the preview's text is:
      """
      INFO start
      ERROR boom
          at Main.run
      WARN slow
      INFO end
      """

  Scenario: The rotate buttons show only for pictures
    Given a 2×2 PNG "a.png"
    And a file "notes.txt" containing:
      """
      hello
      """
    And fileEm is showing <tmp> with the preview on
    When I select "notes.txt"
    Then the preview has no rotate buttons
    When I select "a.png"
    Then the preview has its rotate buttons

  Scenario: A presentation and a workbook show as rich text
    Given a PowerPoint file "talk.pptx" with a slide saying "Hello slides"
    And an Excel file "costs.xlsx" with "Tea" in A1 and "3" in B1
    And fileEm is showing <tmp> with the preview on
    When I select "talk.pptx"
    Then the preview's rich text contains "Hello slides"
    When I select "costs.xlsx"
    Then the preview's rich text contains "Tea"
    When I click the preview's rendered and text button
    Then the preview's text is:
      """
      Costs
      Tea	3

      """

  Scenario: An archive shows the folders and files in it
    Given a ZIP archive "pack.zip" holding "docs/readme.txt, top.txt"
    And fileEm is showing <tmp> with the preview on
    When I select "pack.zip"
    Then the preview's text starts with:
      """
      ZIP archive · 2 files, 1 folder · 2 bytes

      docs/
        readme.txt
      """

  Scenario: A certificate shows its details, its text a click away
    Given the test certificate "server.pem" saved as "server.crt"
    And fileEm is showing <tmp> with the preview on
    When I select "server.crt"
    Then the preview's rich text contains "test.example"
    And the preview's rich text contains "1A:2B:3C"
    And the preview's rich text contains "2036-12-05 09:58:28 UTC"
    When I click the preview's rendered and text button
    Then the preview's text starts with:
      """
      -----BEGIN CERTIFICATE-----
      """

  Scenario: The Tools menu's Base64 tool encodes and decodes
    Given fileEm is showing <tmp>
    When I choose "Base64 encode / decode…" from the Tools menu
    And I type "héllo" into the Base64 input
    And I click "Encode" in the Base64 window
    Then the Base64 result is "aMOpbGxv"
    When I click "Use as input" in the Base64 window
    And I click "Decode" in the Base64 window
    Then the Base64 result is "héllo"
    When I type "not base64!" into the Base64 input
    And I click "Decode" in the Base64 window
    Then the Base64 window says "This isn't Base64: “!” at character 11 can't be in it."

  Scenario: Tab goes from the docked preview to the folder tree, but indents while editing
    Given a file "a.txt" containing:
      """
      one
      """
    And fileEm is showing <tmp> with the preview docked
    When I select "a.txt"
    And I click into the preview's text
    And I press "Tab"
    Then the folder tree has the keyboard focus
    When I press "Tab"
    Then the list has the keyboard focus
    When I edit the previewed file
    And I press "Tab" in the preview's text
    Then the preview's text has the keyboard focus
