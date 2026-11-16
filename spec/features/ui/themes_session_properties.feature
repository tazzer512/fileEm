@ui
Feature: Themes, session restore, properties and About
  Five theme families (Classic, Windows 11, macOS, Adwaita, Aurora), each light and dark. The
  session restores window, tabs, dual pane, hidden files, columns, theme and bookmarks, and is
  saved every 2 s so a crash or logout loses nothing.

  @M15 @java:ThemeTest.unknownOrMissingIdsFallBackToClassic
  Scenario: Unknown theme ids fall back to Classic
    Then the theme id "no-such-theme" means "classic"
    And a missing theme id means "classic"
    And every family is found by its own id: "classic, windows, macos, adwaita, aurora"

  @M15 @java:ThemeTest.classicAddsNoStylesheetsAndEveryOtherFamilyHasALightAndADarkMode
  Scenario: Every family but Classic has a shape sheet shared by its light and dark colours
    Then Classic adds no theme style sheets
    And every other family has one shape sheet and a "-light" and a "-dark" colour sheet

  @M15 @java:ThemeTest.themeStylesheetsParseWithoutErrors
  Scenario: Every theme style sheet loads without errors
    Then every family's style sheets load without parse warnings in light and dark mode

  @M15 @java:ThemeTest.bothModesDefineEveryColorTheShapesUse
  Scenario: Both modes define every colour the shapes use
    Then for every family and mode every colour token used by its shape sheet is defined

  @M15 @new
  Scenario: Text colours have enough contrast in every theme
    Then every text colour has a contrast ratio of at least 4.5 against its background in every family and mode

  @M15 @java:ThemeTest.switchingRestylesOpenWindowsAndKeepsThemeSheetsRightAfterTheAppSheet
  Scenario: Switching restyles open windows; switching mode keeps the family
    Given an open window with its own extra style sheet
    When I pick "Windows 11"
    Then the window is restyled with the Windows 11 light sheets and keeps its own sheet
    When I switch to dark mode
    Then the family is still "Windows 11" with the dark sheets
    When I pick "Aurora"
    Then the window shows Aurora dark
    When I pick "Classic" and light mode
    Then only the app's own sheet is left

  @M15 @java:ThemeTest.dialogsGetTheCurrentTheme
  Scenario: Dialogs get the current theme
    Given the theme is "Adwaita" dark
    When a dialog opens
    Then it has the Adwaita dark styling

  @M15 @java:MainWindowUiTest.themeMenuSwitchesFamilyAndModeAndTheSessionRemembersThem
  Scenario: The theme menu switches family and mode; the session remembers them
    Given fileEm is showing <tmp>
    When I pick "Windows 11" from the palette button
    Then the main window uses the Windows 11 light styling
    When I click the light/dark button
    Then the main window uses the Windows 11 dark styling and not the light one
    When I pick "Aurora" from the palette button
    Then the theme is Aurora, still dark
    And the session has "theme.name" = "aurora"
    And the session has "theme.dark" = "true"

  @M15 @java:MainWindowUiTest.themeMenuMarksTheCurrentThemeWhenOpened
  Scenario: The theme menu marks the current theme
    Given the theme is "Adwaita" dark
    When I open the palette menu
    Then "Adwaita" and "Dark" are marked
    And "Classic" and "Light" are not

  @M15 @manual @new
  Scenario: Each theme looks right
    Then the snapshots of every family in light and dark match the reference look (fonts fall back to the system font when the theme's font is missing)

  @M8 @java:MainWindowUiTest.sessionRestoresTabsAndDualMode
  Scenario: Tabs, the selected tab and the dual pane are restored
    Given the folders "a" and "b"
    And fileEm shows "a" and "b" in two left tabs with "b" selected and the second side shown
    When fileEm restarts with the same session
    Then the left side has 2 tabs and shows "b"
    And the second side is shown

  @M8 @java:MainWindowUiTest.autosaveKeepsSettingsWithoutANormalClose
  Scenario: Autosave keeps settings without a normal close
    Given fileEm shows "a" and "b" in two left tabs, the second side shown and the theme "Adwaita" dark
    When the autosave runs and fileEm is killed
    Then the session file has "theme.name" = "adwaita" and "theme.dark" = "true"
    When fileEm starts from that file
    Then the tabs, their folders and the second side are restored

  @M8 @new
  Scenario: Missing tab folders open their nearest existing parent
    Given a session whose tab shows "a/b/c" and "a/b" no longer exists
    When fileEm starts
    Then the tab shows "a"

  @M8 @new
  Scenario: Window geometry, dividers, hidden files and columns are restored
    Given fileEm at 1000×700 px with hidden files shown, the tree 300 px wide and the Extension column on
    When fileEm restarts with the same session
    Then all of those are the same

  @M8 @linux @new
  Scenario: SIGTERM saves the session and stops operations cleanly
    Given fileEm with a long-running copy
    When the process gets SIGTERM
    Then the session is saved, the copy is cancelled and cleaned up within 3 s, and fileEm exits

  @M8 @new
  Scenario: The session file is shared with the Java app
    Given a session written by the Java app with keys fileEm doesn't know
    When fileEm starts and saves
    Then the unknown keys are still in the file
    And every key it writes uses the Java app's names and formats

  @M7 @java:MainWindowUiTest.altEnterShowsProperties
  Scenario: Alt+Enter shows Properties
    Given a file "a.txt" containing "abc"
    And fileEm is showing <tmp>
    When I select "a.txt"
    And I press "Alt+Enter"
    Then a Properties window for "a.txt" is shown

  @M7 @new
  Scenario: Properties counts folders in the background
    Given a folder "big" with 3 files of 1000 bytes in 2 subfolders
    And fileEm is showing <tmp>
    When I open the Properties of "big"
    Then it shows type "Folder", the location, and the dates
    And it soon shows "2.93 KB (3,000 bytes)" in 3 files and 2 folders
    And closing the window stops the counting

  @M7 @new
  Scenario: Properties of a link and of several items
    Given a link "l" to "t.txt"
    And fileEm is showing <tmp>
    When I open the Properties of "l"
    Then it shows the link's target
    When I open the Properties of "l, t.txt" together
    Then it shows the total size of both

  @M15 @java:MainWindowUiTest.theInfoButtonShowsTheVersion
  Scenario: The info button shows the version
    Given fileEm is showing <tmp>
    Then the toolbar's info button's tooltip contains the app version
    When I click it
    Then the About box shows the version, build date, Qt version and OS
