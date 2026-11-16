@ui @M6
Feature: Columns, list keyboard and selection keys
  Name, Size, Type, Date modified by default; Date created, Date accessed, Extension and
  Attributes can be turned on. Widths, order, visibility and sort are remembered.

  @new
  Scenario: The default columns and the optional ones
    Given fileEm is showing <tmp>
    Then the columns are "Name, Size, Type, Date modified"
    When I turn on "Extension" and "Attributes" in the column header menu
    Then the columns are "Name, Size, Type, Date modified, Extension, Attributes"
    And the session has "columns.extension.visible" = "true"

  @new
  Scenario: Column widths and order are remembered
    Given fileEm is showing <tmp>
    When I make the "Size" column 150 px wide
    And I drag the "Type" column before "Size"
    And fileEm restarts with the same session
    Then the "Size" column is 150 px wide
    And the columns are "Name, Type, Size, Date modified"

  @new
  Scenario Outline: Sorting by every sortable column
    Given files with different names, sizes, types and dates
    And fileEm is showing <tmp>
    When I sort by "<column>"
    Then folders stay first and the files are in "<column>" order, ties by natural name
    Examples:
      | column        |
      | Name          |
      | Size          |
      | Type          |
      | Date modified |
      | Date created  |
      | Extension     |

  @new
  Scenario: Arrow, page and Home/End keys with Shift and Ctrl
    Given 50 files "f01.txt" … "f50.txt"
    And fileEm is showing <tmp>
    When I select "f01.txt"
    And I press "Down"
    Then "f02.txt" is selected
    When I press "Shift+Down"
    Then "f02.txt, f03.txt" is selected
    When I press "Ctrl+Down"
    Then "f02.txt, f03.txt" is selected and the focus is on "f04.txt"
    When I press "End"
    Then "f50.txt" is selected
    When I press "Shift+Home"
    Then all 50 files are selected
    When I press "Home"
    And I press "Page Down"
    Then a file a page further down is selected

  @new
  Scenario: Ctrl+A selects all
    Given the files "a.txt, b.txt, c.txt"
    And fileEm is showing <tmp>
    When I press "Ctrl+A"
    Then "a.txt, b.txt, c.txt" is selected

  @M11 @java:MainWindowUiTest.spaceMarksItemsThatStayWhileArrowsMove
  Scenario: Space marks items that stay while the arrows move the cursor
    Given the files "a.txt, b.txt, c.txt, my file.txt, z.txt"
    And fileEm is showing <tmp>
    When I select "a.txt"
    And I press "Space"
    Then "a.txt" is selected
    When I press "Down" twice
    Then "a.txt" is selected
    When I press "Space"
    Then "a.txt, c.txt" is selected
    When I press "Space"
    Then "a.txt" is selected and the focus stays on "c.txt"
    When I type "z"
    Then the focus is on "z.txt" and "a.txt" is selected
    When I press "Space"
    Then "a.txt, z.txt" is selected
    When I switch to the "Large icons" view and mark "my file.txt" with Space
    Then "a.txt, my file.txt, z.txt" is selected
    When I click "c.txt"
    And I press "Down"
    Then "my file.txt" is selected
    When I type "my f" and press "Space"
    Then the type-ahead continues with the space and "my file.txt" is selected

  @new
  Scenario: Ctrl+Space toggles the focused item
    Given the files "a.txt, b.txt"
    And fileEm is showing <tmp>
    When I select "a.txt"
    And I press "Ctrl+Down"
    And I press "Ctrl+Space"
    Then "a.txt, b.txt" is selected
