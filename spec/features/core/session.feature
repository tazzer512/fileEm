@M2
Feature: Session file
  Everything persisted lives in one Java-compatible `session.properties` in the config folder
  (Linux `$XDG_CONFIG_HOME/fileem`, Windows `%APPDATA%\fileEm`), shared with the Java and Rust apps.
  Writes are atomic and only happen when something changed.

  @java:SessionTest.roundTripsValuesThroughTheFile
  Scenario: Values survive a save and a load
    Given a session file "cfg/sub/session.properties" that does not exist yet
    When I put text "a b=c:ü", int 42, double 0.25 and bool true and save
    Then the file exists, its missing parent folders created
    And loading it gives text "a b=c:ü", int 42, double 0.25 and bool true

  @java:SessionTest.returnsDefaultsForMissingOrMalformedValues
  Scenario: Missing or malformed values give the default
    Given a session with "notANumber" = "x"
    Then int "missing" with default 7 is 7
    And int "notANumber" with default 7 is 7
    And double "notANumber" with default 1.5 is 1.5
    And bool "missing" with default false is false
    And text "missing" with no default is missing

  @java:SessionTest.removePrefixOnlyRemovesMatchingKeys
  Scenario: Removing a prefix removes only keys under it
    Given a session with "left.tab.0", "left.tab.1" and "left.tabs" = "2"
    When I remove the prefix "left.tab."
    Then "left.tab.0" and "left.tab.1" are gone
    And "left.tabs" is still 2

  @java:SessionTest.corruptFileStartsEmptyInsteadOfFailing
  Scenario: A corrupt file starts an empty session
    Given a session file containing invalid escapes and binary garbage
    When I load it
    Then text "k" with default "d" is "d"

  @java:SessionTest.saveWritesOnlyWhenSomethingChanged
  Scenario: Unchanged contents are not written again
    Given a saved session with "a" = "1"
    When I delete the file and save again without changes
    Then the file is not written
    And a background save has nothing to write either
    When I put "a" = "2" and save
    Then loading it gives "a" = "2"

  @java:SessionTest.backgroundSaveWritesTheFileAndLeavesNoTempFiles
  Scenario: A background save renames its temp file into place
    When I put "theme.name" = "aurora" and save in the background
    Then loading it gives "theme.name" = "aurora"
    And the session's folder holds only "session.properties"

  @java:SessionTest.anOlderBackgroundWriteNeverReplacesANewerSave
  Scenario: An older background write never replaces a newer save
    Given a background save of "v" = "old" that is held before writing
    When I put "v" = "new" and save synchronously
    And the held background save is released
    Then loading it gives "v" = "new"

  @java:SessionTest.aFailedSaveIsRetriedOnTheNextSave
  Scenario: A failed save is retried
    Given the session's folder path is blocked by a file
    When I put "a" = "1" and save
    Then the save fails without an error dialog
    When the blocking file is removed and I save again without changes
    Then loading it gives "a" = "1"

  @new
  Scenario: The config folder per platform
    Then on Linux the session lives in "$XDG_CONFIG_HOME/fileem" (default "~/.config/fileem")
    And on Windows the session lives in "%APPDATA%\fileEm"
