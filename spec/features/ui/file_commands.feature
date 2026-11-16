@ui @M7
Feature: Creating, renaming and deleting from the keyboard
  F7 / Ctrl+Shift+N new folder, F2 rename (only the base name preselected), Del / F8 to Trash,
  Shift+Del delete permanently after confirming. New items are selected.

  @java:MainWindowUiTest.f7CreatesAFolderAndSelectsIt
  Scenario: F7 creates a folder and selects it
    Given fileEm is showing <tmp>
    When I press "F7"
    And I answer the dialog with "Fresh"
    Then the folder "Fresh" exists
    And "Fresh" is selected

  @new
  Scenario: Ctrl+Shift+N creates a folder too
    Given fileEm is showing <tmp>
    When I press "Ctrl+Shift+N"
    And I answer the dialog with "Other"
    Then the folder "Other" exists

  @java:MainWindowUiTest.f2RenamesKeepingTheExtension
  Scenario: F2 renames; only the base name is preselected
    Given a file "old.txt" containing "x"
    And fileEm is showing <tmp>
    When I select "old.txt"
    And I press "F2"
    And I answer the dialog with "new"
    Then the file "new.txt" exists
    And the file "old.txt" does not exist
    And the list shows "new.txt"

  @java:MainWindowUiTest.renameRefusesAnExistingName
  Scenario: Rename refuses an existing name and keeps the dialog open
    Given a file "a.txt" containing "a.txt"
    And a file "b.txt" containing "b.txt"
    And fileEm is showing <tmp>
    When I select "a.txt"
    And I press "F2"
    And I answer the dialog with "b"
    Then the dialog is still open, showing an error
    And the file "a.txt" contains "a.txt"
    And the file "b.txt" contains "b.txt"

  @new
  Scenario: A case-only rename works
    Given a file "readme.txt" containing "x"
    And fileEm is showing <tmp>
    When I select "readme.txt"
    And I press "F2"
    And I answer the dialog with "README"
    Then the list shows "README.txt"

  @new
  Scenario: Invalid names are refused in the dialog
    Given fileEm is showing <tmp>
    When I press "F7"
    And I answer the dialog with "a/b"
    Then the dialog is still open, showing an error

  @java:MainWindowUiTest.shiftDeleteDeletesPermanentlyAfterConfirmation
  Scenario: Shift+Del deletes permanently after confirmation
    Given a file "gone.txt" containing "x"
    And a file "sub/inner.txt" containing "x"
    And a file "stays.txt" containing "x"
    And fileEm is showing <tmp>
    When I select "sub, gone.txt"
    And I press "Shift+Delete"
    And I click "Cancel" in the dialog
    Then the file "gone.txt" exists
    When I press "Shift+Delete"
    And I click "Delete" in the dialog
    Then "gone.txt" and "sub" do not exist
    And the list shows "stays.txt"

  @new
  Scenario: Del and F8 move to the Trash after confirming
    Given a test trash
    And a file "t.txt" containing "x"
    And fileEm is showing <tmp>
    When I select "t.txt"
    And I press "Delete"
    And I click "Move to Trash" in the dialog
    Then "t.txt" is in the test trash
    And the list is empty

  @new
  Scenario: Operation errors are listed afterwards
    Given a file "ro/x.txt" containing "x" in a read-only folder "ro"
    And fileEm is showing "ro"
    When I select "x.txt"
    And I press "Shift+Delete"
    And I click "Delete" in the dialog
    Then a dialog says "x.txt"
